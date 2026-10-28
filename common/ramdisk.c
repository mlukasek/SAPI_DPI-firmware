// RAM disk ZRMD-1 / ZRD-1V and RMD-1, see ramdisk.h.
//
// The cache: the pages of the RAM pool (pool.h) that no card took and no job borrowed, 4 KB each; a slot is a
// page of the pool. Each disk's map[] finds the slot of a block in one step (core 1, the Z80 waits for each
// byte). Core 0 owns the files: it loads a block into a free slot (not visible to core 1 yet) and then publishes it
// in map[] under the lock; before a slot is reused it is taken out of map[] under the lock and written back if the
// Z80 changed it. Core 1 tells core 0 which block it waits for (miss) and which blocks the Z80 enters (touch ring);
// core 0 reads AHEAD blocks ahead of every touched block, so a stream (CP/M records, Bad Apple pages) finds its next
// block in the cache. A changed block goes to the SD card write_delay_ms after its first change (DPI.INI, 4 s), when
// evicted, or on a flush.
//
// All the disks share the cache (RMD-1 since 2026-10-17; several pieces of each since 2026-10-19): a block is
// ID(disk, block), each disk its own image, map[] and registers from the pool, so a disk that is off costs nothing.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "board.h"
#include "ff.h"
#include "devio.h"
#include "dpi_lock.h"
#include "warm.h"
#include "config.h"
#include "cards.h"
#include "ramdisk.h"
#include "sdhealth.h"
#include "shell.h"
#include "pool.h"
#include "zrd.h"

#define BLK_SHIFT 12
#define BLK (1u << BLK_SHIFT)
#define ZRD_NBLK 1024                   // 4 MB
#define RMD_NBLK 256                    // 1 MB
#define DISKS (2 * CARD_MAX)            // ZRD pieces and RMD pieces
#define ID(d, b) ((int)(d) << 10 | (int)(b))    // a block of the cache: the disk and the block in it (4 MB = 10 bits)
#define ID_DISK(id) ((id) >> 10)
#define ID_BLK(id) ((id) & 1023)
#define SLOTS POOL_MAX_PAGES            // slot = page of the pool; pool_pages of them exist (until 2026-10-19 a
                                        // static 176 KB, of which the memory window of the DPI-1 borrowed 16 KB)
#define AHEAD 3                         // blocks read ahead of a stream
#define TOUCH 16
#define QUEUE 16
// A changed block waits this long after its first change, then it goes to the card even when the Z80 keeps writing
// it (2026-10-20, Martin: up to 5 s lost at a power cut is fine). Until then: 0.5 s after the last write, so a block
// the Z80 wrote all the time stayed off the card until evicted, and one written in bursts went at every pause
// (Prince of Persia: 1570 blocks an hour). DPI.INI write_delay_ms in the section of the disk.
#define WRITE_DELAY_MS 4000
#define WRITE_DELAY_MIN 100
#define WRITE_DELAY_MAX 60000

typedef struct {
    int idx;                            // in disk[]
    bool rmd, zrmd, readonly;
    bool open_;
    uint8_t base;
    uint8_t write_enable;               // ZRMD-1 S1-S4: bit n = MB n writable
    uint32_t nblk;                      // blocks in the image (0 = off)
    volatile int16_t *map;              // block -> slot or -1 (written under the lock; core 1 also polls it)
    FIL fil;
    uint32_t write_delay;               // ms after the first change of a block (WRITE_DELAY_MS)
    bool unsynced;                      // blocks written, the directory entry not updated yet (f_sync)
    uint32_t sync_ms;                   // the last f_sync
    char path[64], name[12], tag[24];
    uint8_t was_loaded[ZRD_NBLK / 8];   // blocks that have been in the cache: a miss on one was read ahead too early
                                        // or thrown out (the cache too small for the pattern)
    // registers (core 1, the lock)
    uint32_t addr;                      // ZRD: A21..A0
    uint8_t rowmask, row, latch;        // RMD: row (A16-A19), the latch
    uint16_t raddr;                     // RMD: A0-A15, counts on with every access, no carry into the row
    volatile uint32_t reads, writes;
    volatile bool muted;                // ramdisk_mute: a physical card on the ports, its data writes not stored
} disk_t;

static disk_t *disk[DISKS];
static int n_disk;
static disk_t *zrd[CARD_MAX], *rmd[CARD_MAX];
static int n_zrd, n_rmd;

static int16_t slot_blk[SLOTS];         // slot -> block ID or -1 (core 0; changed under the lock)
static uint32_t slot_use[SLOTS];        // last use (core 1 tick)
static volatile uint32_t slot_gen[SLOTS];       // incremented by every write (core 1)
static volatile uint32_t slot_saved[SLOTS];     // generation that is on the SD card (core 0; core 1 compares)
static volatile uint32_t slot_wtime[SLOTS];     // ms of the first write that is not on the SD card

static dpi_lock_t lock;
static volatile bool away;              // the SD card is lent to the PC
static bool cache_ready;

// the core 1 side (lock)
static volatile uint32_t tick;          // use counter, incremented by both cores (under the lock)
static int last_blk = -1;
static volatile int32_t miss = -1;      // the block core 1 waits for
static volatile uint16_t touch[TOUCH];
static volatile uint32_t touch_head, touch_tail;

// core 0
static int16_t queue[QUEUE];
static int qn;

// statistics
static volatile uint32_t misses, stall_us_max, stall_us_total;
static uint32_t loads, ahead_loads, writebacks, load_us_max;
// The writes to the SD card (2026-10-21: the Z80 waited up to 220 ms for a block one night, the longest pass of the
// main loop; suspect: the card busy while it writes, SD allows 250 ms): the longest block and f_sync, when, and how
// many took 50 ms or more.
#define SD_SLOW_US 50000u
static uint32_t wb_us_max, wb_max_ms, sync_us_max, sync_max_ms, sd_slow;

static void sd_time(uint32_t t, uint32_t *max, uint32_t *at) {
    if (t >= SD_SLOW_US) sd_slow++;
    if (t > *max) {
        *max = t;
        *at = to_ms_since_boot(get_absolute_time());
    }
}

static FRESULT timed_sync(FIL *f) {
    uint32_t t = time_us_32();
    FRESULT fr = f_sync(f);
    sd_time(time_us_32() - t, &sync_us_max, &sync_max_ms);
    return fr;
}
enum { WB_DELAY, WB_EVICT, WB_FLUSH, WB_TAKEN, WB_N };  // why a block went to the card
static uint32_t wb_why[WB_N], syncs;
static uint32_t load_errors, write_errors;
static FRESULT last_error;
static bool load_failed;                // the block the Z80 waits for could not be read
static uint32_t miss_queued, miss_cold, miss_evicted, poll_gap_max, poll_last;   // why the Z80 had to wait

// ---- core 1: the Z80 side ----

static void __not_in_flash_func(note_block)(int id) {
    if (id == last_blk) return;
    last_blk = id;
    if (touch_head - touch_tail < TOUCH) {
        touch[touch_head % TOUCH] = (uint16_t)id;
        touch_head++;
    }
}

// the slot of block b of disk d, waiting for core 0 when it is not in the cache; -1 = no data (beyond the image,
// or the SD card is with the PC). Returns with the lock held.
static int __not_in_flash_func(slot_of)(disk_t *d, uint32_t b) {
    uint32_t t0 = 0;
    for (;;) {
        dpi_lock(&lock);
        if (b >= d->nblk) return -1;
        int s = d->map[b];
        if (s >= 0) {
            if (t0) {
                uint32_t dt = time_us_32() - t0;
                stall_us_total += dt;
                if (dt > stall_us_max) stall_us_max = dt;
            }
            return s;
        }
        if (away) return -1;
        if (!t0) {
            t0 = time_us_32();
            misses++;
        }
        miss = ID(d->idx, b);
        dpi_unlock(&lock);
        while (d->map[b] < 0 && !away) {    // core 0 loads it (the Z80 is in WAIT)
            if (miss < 0) miss = ID(d->idx, b); // core 0 could not (an SD card error): ask again, it tries once more
            tight_loop_contents();
        }
    }
}

// slot_of, the hit inline: core 1 does not call it, save its registers and load its addresses just for a block that
// is in the cache (2026-10-20, docs/mereni.md: the Z80 waits for this). Returns with the lock held.
static __force_inline int slot_lock(disk_t *d, uint32_t b) {
    dpi_lock(&lock);
    if (b < d->nblk) {
        int s = d->map[b];
        if (s >= 0) return s;
    }
    dpi_unlock(&lock);
    return slot_of(d, b);
}

// the piece of a port: the second only when the port is among its own
static __force_inline disk_t *zrd_of(uint8_t port) {
    return n_zrd > 1 && (uint8_t)(port - zrd[1]->base) < 4 ? zrd[1] : zrd[0];
}

static __force_inline disk_t *rmd_of(uint8_t port) {
    return n_rmd > 1 && (uint8_t)(port - rmd[1]->base) < 8 ? rmd[1] : rmd[0];
}

static inline void __not_in_flash_func(advance)(disk_t *d) {
    d->addr = (d->addr & ~0xFFu) | ((d->addr + 1) & 0xFFu);   // A0-A7 only: no carry into A8
}

static uint8_t __not_in_flash_func(rd_read)(uint8_t port) {
    disk_t *d = zrd_of(port);
    uint8_t r = port - d->base;
    if (r) {                            // ZRD-1V: nothing drives the bus, FFh is read and loaded into the register
        dpi_lock(&lock);
        if (r == 1) d->addr |= 0xFF;
        else if (r == 2) d->addr |= 0xFF00;
        else d->addr = (d->addr & 0xFFFF) | (0x3Fu << 16);
        dpi_unlock(&lock);
        return 0xFF;
    }
    uint32_t a = d->addr;
    int s = slot_lock(d, a >> BLK_SHIFT);
    uint8_t v = 0xFF;
    if (s >= 0) {
        v = pool_page(s)[a & (BLK - 1)];
        slot_use[s] = ++tick;
        note_block(ID(d->idx, a >> BLK_SHIFT));
    }
    advance(d);
    d->reads++;
    dpi_unlock(&lock);
    return v;
}

static void __not_in_flash_func(rd_write)(uint8_t port, uint8_t v) {
    disk_t *d = zrd_of(port);
    uint8_t r = port - d->base;
    if (r) {
        dpi_lock(&lock);
        if (r == 1) d->addr = (d->addr & ~0xFFu) | v;
        else if (r == 2) d->addr = (d->addr & ~0xFF00u) | ((uint32_t)v << 8);
        else d->addr = (d->addr & 0xFFFF) | ((uint32_t)(v & 0x3F) << 16);
        dpi_unlock(&lock);
        return;
    }
    if (d->muted) return;                // the byte belongs to the physical card
    uint32_t a = d->addr;
    bool allowed = !d->readonly && (!d->zrmd || (d->write_enable >> (a >> 20) & 1));
    int s = -1;
    if (allowed) s = slot_lock(d, a >> BLK_SHIFT);  // returns with the lock held
    else dpi_lock(&lock);
    if (s >= 0) {
        pool_page(s)[a & (BLK - 1)] = v;
        slot_use[s] = ++tick;
        if (slot_gen[s] == slot_saved[s]) slot_wtime[s] = to_ms_since_boot(get_absolute_time());
        slot_gen[s]++;
        note_block(ID(d->idx, a >> BLK_SHIFT));
    }
    advance(d);
    d->writes++;
    dpi_unlock(&lock);
}

// RMD-1 (SAPIemu docs/desky/RMD-1.md, decoder PROM of the manual): base+0 row (A16-A19; 256 KB: A16, A17),
// base+1 A8-A15 with A0-A7 = 00h, base+5 the same with 80h, base+3 "prepare read" (the latch takes the byte, the
// address counts on), base+2 data: a read gives the latch and fetches the next byte, a write stores the byte.
// Only base+2 drives the bus on a read.
static inline uint32_t __not_in_flash_func(rm_full)(disk_t *d) {
    return (uint32_t)(d->row & d->rowmask) << 16 | d->raddr;
}

static void __not_in_flash_func(rm_fetch)(disk_t *d) {     // latch = the byte at the address, the address + 1
    uint32_t a = rm_full(d);
    int s = slot_lock(d, a >> BLK_SHIFT);                   // returns with the lock held
    d->latch = s >= 0 ? pool_page(s)[a & (BLK - 1)] : 0xFF;
    if (s >= 0) {
        slot_use[s] = ++tick;
        note_block(ID(d->idx, a >> BLK_SHIFT));
    }
    d->raddr++;
    dpi_unlock(&lock);
}

static uint8_t __not_in_flash_func(rmd_read)(uint8_t port) {
    disk_t *d = rmd_of(port);
    uint8_t v = d->latch;
    rm_fetch(d);
    d->reads++;
    return v;
}

static void __not_in_flash_func(rmd_write)(uint8_t port, uint8_t v) {
    disk_t *d = rmd_of(port);
    switch ((uint8_t)(port - d->base)) {
    case 0: d->row = v & 0x0F; return;
    case 1: d->raddr = (uint16_t)(v << 8); return;
    case 5: d->raddr = (uint16_t)(v << 8 | 0x80); return;
    case 3: rm_fetch(d); return;
    default: break;
    }
    uint32_t a = rm_full(d);
    int s = slot_lock(d, a >> BLK_SHIFT);
    if (s >= 0) {
        pool_page(s)[a & (BLK - 1)] = v;
        slot_use[s] = ++tick;
        if (slot_gen[s] == slot_saved[s]) slot_wtime[s] = to_ms_since_boot(get_absolute_time());
        slot_gen[s]++;
        note_block(ID(d->idx, a >> BLK_SHIFT));
    }
    d->raddr++;
    d->writes++;
    dpi_unlock(&lock);
}

// ---- core 0: the images ----

static disk_t *disk_of(int id) {
    return disk[ID_DISK(id)];
}

// A changed block goes to the card from a copy (2026-10-20). The SD driver takes the CRC of a block before its DMA
// sends it; a Z80 write into the page in between made the card refuse the block ("Block Write not accepted", token
// EBh = CRC error): 277 errors in 4.5 hours of Prince of Persia, at SPI 24 and 12 MHz alike. NULL: no page for it
// (the pool was short), straight from the cache as before.
static uint8_t *bounce;

static bool write_back(int s, int why) {
    uint32_t gen = slot_gen[s];
    int id = slot_blk[s];
    if (gen == slot_saved[s] || id < 0 || disk_of(id)->readonly) return true;
    disk_t *d = disk_of(id);
    const uint8_t *src = pool_page(s);
    if (bounce) {                       // after gen was read: a write during the copy is written again later
        memcpy(bounce, src, BLK);
        src = bounce;
    }
    UINT bw;
    uint32_t t = time_us_32();
    FRESULT fr = f_lseek(&d->fil, (FSIZE_t)ID_BLK(id) << BLK_SHIFT);
    if (fr == FR_OK) fr = f_write(&d->fil, src, BLK, &bw);
    sd_time(time_us_32() - t, &wb_us_max, &wb_max_ms);
    if (fr != FR_OK || bw != BLK) {
        write_errors++;
        last_error = fr;
        sd_health_error("RAM disk write", fr);
        return false;
    }
    slot_saved[s] = gen;                // a write meanwhile leaves it changed: written again later (its slot_wtime is
    writebacks++;                       // the old one, so soon: the delay never grows past write_delay)
    wb_why[why]++;
    d->unsynced = true;
    return true;
}

// The least recently used slot. The age is taken with a sign: core 1 moves tick on all the time, and a slot it
// has just used may be newer than the tick read here; as unsigned that "-1" was the oldest of all, and the block
// the Z80 was reading (or the one just read ahead) was thrown out (measured 2026-10-15: 1 miss in 6 blocks).
//
// Unchanged blocks first (2026-10-20, plan point 8; 'ramdisk evict lru' turns it off): a changed block has to be
// written before its slot is reused, and a hot one (the frame buffers of Prince of Persia, the directory of CP/M)
// read again soon after. When an unchanged block is among the oldest quarter of the cache, it goes instead of an
// older changed one. tests/z80/zrdload.asm (docs/mereni.md): frames like PoP that do not fit the cache, 67 % fewer
// SD writes and 55 % less waiting of the Z80; frames that fit, the same as LRU. Worse only with most of the cache
// changed and rewritten (32 of 42 blocks: a third fewer writes, twice the waits), not seen in CP/M or PoP.
static bool evict_clean = true;
static int evict_window = 4;            // the oldest 1/N of the cache ('ramdisk evict clean N')
static uint32_t evict_dirty, evict_clean_n, evict_preferred;  // evictions of changed / unchanged blocks; unchanged
                                                              // ones taken instead of an older changed one

static uint32_t age_of(int s, uint32_t now) {
    int32_t dt = (int32_t)(now - slot_use[s]);
    return dt > 0 ? (uint32_t)dt : 0;
}

static int victim(void) {
    int best = -1, clean = -1, n = 0;
    uint32_t oldest = 0, oldest_clean = 0, now = tick;
    for (int s = 0; s < pool_pages; s++) {
        if (!pool_is_cache(s)) continue;    // a card took it, or a job borrowed it (pool.h)
        if (slot_blk[s] < 0) return s;
        n++;
        uint32_t age = age_of(s, now);
        if (best < 0 || age > oldest) {
            best = s;
            oldest = age;
        }
        if (slot_gen[s] == slot_saved[s] && (clean < 0 || age > oldest_clean)) {
            clean = s;
            oldest_clean = age;
        }
    }
    if (best < 0 || clean == best || !evict_clean || clean < 0) return best;
    int older = 0;                      // slots older than the oldest unchanged one
    for (int s = 0; s < pool_pages; s++) {
        if (pool_is_cache(s) && slot_blk[s] >= 0 && age_of(s, now) > oldest_clean) older++;
    }
    if (older * evict_window > n) return best;
    evict_preferred++;
    return clean;
}

void ramdisk_evict_clean(bool on, int window) {
    evict_clean = on;
    if (window >= 2 && window <= 64) evict_window = window;
}

static bool load(int id, bool ahead) {
    disk_t *d = disk_of(id);
    int b = ID_BLK(id);
    if (d->map[b] >= 0 || !d->open_) return true;
    int s = victim();
    if (s < 0) return false;            // no page for the cache (pool.h keeps at least POOL_LEND_MIN)
    if (slot_blk[s] >= 0) {
        int old = slot_blk[s];
        if (slot_gen[s] != slot_saved[s]) evict_dirty++;
        else evict_clean_n++;
        dpi_lock(&lock);                // out of sight of core 1 first, then the old content goes to the card
        disk_of(old)->map[ID_BLK(old)] = -1;
        dpi_unlock(&lock);
        if (!write_back(s, WB_EVICT)) { // the SD card failed: the old block stays (it was lost before 2026-10-20)
            dpi_lock(&lock);
            disk_of(old)->map[ID_BLK(old)] = (int16_t)s;
            dpi_unlock(&lock);
            return false;
        }
        slot_blk[s] = -1;
    }
    uint32_t t = time_us_32();
    UINT br = 0;
    FRESULT fr = f_lseek(&d->fil, (FSIZE_t)b << BLK_SHIFT);
    if (fr == FR_OK) fr = f_read(&d->fil, pool_page(s), BLK, &br);
    if (fr != FR_OK) {
        load_errors++;
        last_error = fr;
        sd_health_error("RAM disk read", fr);
        return false;
    }
    if (br < BLK) memset(pool_page(s) + br, 0xFF, BLK - br);
    t = time_us_32() - t;
    if (t > load_us_max) load_us_max = t;
    loads++;
    d->was_loaded[b >> 3] |= (uint8_t)(1u << (b & 7));
    if (ahead) ahead_loads++;
    dpi_lock(&lock);
    slot_blk[s] = (int16_t)id;
    slot_gen[s] = slot_saved[s] = 0;
    slot_use[s] = ++tick;
    d->map[b] = (int16_t)s;
    dpi_unlock(&lock);
    return true;
}

static void enqueue(int id) {
    disk_t *d = disk_of(id);
    if ((uint32_t)ID_BLK(id) >= d->nblk || d->map[ID_BLK(id)] >= 0) return;
    for (int i = 0; i < qn; i++) if (queue[i] == id) return;
    if (qn < QUEUE) queue[qn++] = (int16_t)id;
}

void ramdisk_poll(void) {
    if (away || !n_disk) return;
    uint32_t now_us = time_us_32();
    if (poll_last && now_us - poll_last > poll_gap_max) poll_gap_max = now_us - poll_last;
    poll_last = now_us;
    int32_t m = miss;
    static uint32_t retry_at;           // after an SD card error: not in every pass (the card's time-outs would
    if (m >= 0 && (!load_failed || (int32_t)(now_us - retry_at) >= 0)) {   // starve USB and the rest of the loop)
        disk_t *d = disk_of(m);
        int b = ID_BLK(m);
        bool queued = false;
        for (int i = 0; i < qn; i++) if (queue[i] == m) queued = true;
        if (queued) miss_queued++;
        else if (d->was_loaded[b >> 3] & (1u << (b & 7))) miss_evicted++;
        else miss_cold++;
        load(m, false);
        load_failed = d->map[b] < 0;
        if (load_failed && sd_health_recover_now()) {   // the card restarted: at once, the Z80 is in WAIT and
            load(m, false);                             // the devio watchdog answers FFh after 50 ms
            load_failed = d->map[b] < 0;
        }
        if (load_failed) retry_at = now_us + 100000u;   // it stays asked for, tried again in 100 ms
        else if (miss == m) miss = -1;
    }
    if (load_failed) return;            // no read-ahead or write-back while the card fails
    while (touch_tail != touch_head) {  // the Z80 entered a block: read ahead of it, within its disk
        int id = touch[touch_tail % TOUCH];
        touch_tail++;
        for (int k = 1; k <= AHEAD; k++) {
            if ((uint32_t)(ID_BLK(id) + k) < disk_of(id)->nblk) enqueue(id + k);
        }
    }
    if (qn && miss < 0) {               // one block per pass, so a miss never waits long
        int id = queue[0];
        memmove(queue, queue + 1, (size_t)(--qn) * sizeof(queue[0]));
        if (disk_of(id)->map[ID_BLK(id)] < 0) load(id, true);
    }
    if (miss >= 0) return;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    for (int s = 0; s < pool_pages; s++) {  // a changed block write_delay after its first change, one per pass
        if (slot_blk[s] >= 0 && slot_gen[s] != slot_saved[s] &&
            now - slot_wtime[s] >= disk_of(slot_blk[s])->write_delay) {
            write_back(s, WB_DELAY);
            return;
        }
    }
    // The directory entry (time, size) once per write_delay, no longer after every block (2026-10-20): f_sync
    // wrote the same directory sector each time, the most rewritten sector of the card. The blocks themselves
    // are on the card already (whole sectors go past the buffer of the FIL).
    for (int i = 0; i < n_disk; i++) {
        disk_t *d = disk[i];
        if (d->unsynced && d->open_ && now - d->sync_ms >= d->write_delay) {
            timed_sync(&d->fil);
            d->unsynced = false;
            d->sync_ms = now;
            syncs++;
            return;
        }
    }
}

void ramdisk_flush(void) {
    if (!n_disk) return;
    for (int s = 0; s < pool_pages; s++) write_back(s, WB_FLUSH);
    for (int i = 0; i < n_disk; i++) {
        if (disk[i]->open_) timed_sync(&disk[i]->fil);
        disk[i]->unsynced = false;
    }
}

// over a restart of the DPI (warm.h): the registers the Z80 set; warm.c calls without a disk, so a pair of
// functions per disk
static void keep_save_d(disk_t *d, void *buf) {
    uint8_t *p = buf;
    dpi_lock(&lock);
    if (d->rmd) {
        p[0] = d->row;
        p[1] = (uint8_t)d->raddr;
        p[2] = (uint8_t)(d->raddr >> 8);
        p[3] = d->latch;
    } else {
        memcpy(p, &d->addr, sizeof(d->addr));
    }
    dpi_unlock(&lock);
}

static void keep_restore_d(disk_t *d, const void *buf) {
    const uint8_t *p = buf;
    if (d->rmd) {
        d->row = p[0] & 0x0F;
        d->raddr = (uint16_t)(p[1] | p[2] << 8);
        d->latch = p[3];
    } else {
        memcpy(&d->addr, p, sizeof(d->addr));
        d->addr &= 0x3FFFFF;
    }
}

#define KEEP(i) \
    static void keep_save_##i(void *buf) { keep_save_d(disk[i], buf); } \
    static void keep_restore_##i(const void *buf) { keep_restore_d(disk[i], buf); }
KEEP(0)
KEEP(1)
KEEP(2)
KEEP(3)
static void (*const keep_save[DISKS])(void *) = {keep_save_0, keep_save_1, keep_save_2, keep_save_3};
static void (*const keep_restore[DISKS])(const void *) = {keep_restore_0, keep_restore_1, keep_restore_2,
                                                          keep_restore_3};

void ramdisk_reset(void) {
    dpi_lock(&lock);
    for (int i = 0; i < n_zrd; i++) {
        if (zrd[i]->zrmd) zrd[i]->addr &= 0xFFFF;  // ZRMD-1: /RES clears the A16-A21 latch; ZRD-1V keeps everything
    }
    dpi_unlock(&lock);
}

static void drop_cache(void) {
    dpi_lock(&lock);
    for (int i = 0; i < n_disk; i++) {
        for (uint32_t b = 0; b < disk[i]->nblk; b++) disk[i]->map[b] = -1;
    }
    dpi_unlock(&lock);
    for (int s = 0; s < pool_pages; s++) {
        slot_blk[s] = -1;
        slot_gen[s] = slot_saved[s] = 0;
    }
    qn = 0;
}

void ramdisk_sd_leaving(void) {
    if (!n_disk) return;
    ramdisk_flush();
    away = true;                        // the Z80 reads FFh, writes are lost, while the PC has the card
    for (int i = 0; i < n_disk; i++) {
        if (disk[i]->open_) {
            f_close(&disk[i]->fil);
            disk[i]->open_ = false;
        }
    }
}

void ramdisk_sd_back(void) {
    if (!n_disk) return;
    drop_cache();                       // the PC may have changed the images
    load_failed = false;                // a failure before: try again at once, not after a stale retry_at (12.3)
    for (int i = 0; i < n_disk; i++) {
        disk_t *d = disk[i];
        d->open_ = f_open(&d->fil, d->path, d->readonly ? FA_READ : (FA_READ | FA_WRITE)) == FR_OK;
        if (!d->open_) config_problem("%s: %s cannot be opened again", d->name, d->path);
    }
    away = false;
}

// ---- configuration ----

static void cache_init(void) {
    if (cache_ready) return;
    for (int s = 0; s < SLOTS; s++) slot_blk[s] = -1;
    cache_ready = true;
}

bool ramdisk_page_taken(int s) {
    cache_init();
    int id = slot_blk[s];
    if (id < 0) return true;
    disk_t *d = disk_of(id);
    dpi_lock(&lock);                    // out of sight of core 1, then its content back to the card
    d->map[ID_BLK(id)] = -1;
    dpi_unlock(&lock);
    if (!write_back(s, WB_TAKEN)) {     // the SD card failed: the block stays in the cache
        dpi_lock(&lock);
        d->map[ID_BLK(id)] = (int16_t)s;
        dpi_unlock(&lock);
        return false;
    }
    slot_blk[s] = -1;
    return true;
}

// a new image of E5h (an empty CP/M disk), a page of the pool borrowed for it
static FRESULT create_image(FIL *f, const char *path, uint32_t blocks) {
    uint8_t *e5 = pool_lend("RAM disk image", BLK);
    if (!e5) return FR_NOT_ENOUGH_CORE;
    memset(e5, 0xE5, BLK);
    FRESULT fr = f_open(f, path, FA_WRITE | FA_CREATE_NEW);
    if (fr == FR_NO_PATH) {
        char dir[64];
        strcpy(dir, path);
        char *sl = strrchr(dir, '/');
        if (sl) *sl = 0;
        f_mkdir(dir);
        fr = f_open(f, path, FA_WRITE | FA_CREATE_NEW);
    }
    if (fr != FR_OK) {
        pool_return(e5);
        return fr;
    }
    f_expand(f, (FSIZE_t)blocks << BLK_SHIFT, 1);
    for (uint32_t b = 0; b < blocks && fr == FR_OK; b++) {
        UINT bw;
        fr = f_write(f, e5, BLK, &bw);
    }
    f_close(f);
    pool_return(e5);
    return fr;
}

// a new disk: its record and its map from the pool, the image (created when missing) open
static disk_t *new_disk(const char *who, uint32_t max_blk, const char *path, bool ro) {
    if (n_disk >= DISKS) return NULL;
    disk_t *d = pool_take(who, sizeof(disk_t));
    if (!d) return NULL;
    d->map = pool_take(who, max_blk * sizeof(int16_t));
    if (!d->map) return NULL;           // the record stays taken: the pool does not give back (a rare case)
    for (uint32_t b = 0; b < max_blk; b++) d->map[b] = -1;
    cache_init();
    if (!ro && !bounce) bounce = pool_take("RAM disk write-back", BLK);
    d->readonly = ro;
    d->write_delay = WRITE_DELAY_MS;
    d->unsynced = false;
    d->sync_ms = 0;
    snprintf(d->path, sizeof(d->path), "0:/%s", path[0] == '/' ? path + 1 : path);
    FILINFO fi;
    if (f_stat(d->path, &fi) != FR_OK) {
        uint32_t t = to_ms_since_boot(get_absolute_time());
        FRESULT fr = create_image(&d->fil, d->path, max_blk);
        config_log("%s: created %s, %lu KB of E5h (%lu ms, FatFs %d)", who, d->path, (unsigned long)(max_blk * 4),
                   (unsigned long)(to_ms_since_boot(get_absolute_time()) - t), fr);
    }
    d->open_ = f_open(&d->fil, d->path, ro ? FA_READ : (FA_READ | FA_WRITE)) == FR_OK;
    sd_health_track(&d->fil);           // after a recovery of the card the image goes on (sdhealth.h)
    if (!d->open_) return d;
    d->nblk = (uint32_t)((f_size(&d->fil) + BLK - 1) >> BLK_SHIFT);
    if (d->nblk > max_blk) d->nblk = max_blk;
    return d;
}

// DPI.INI write_delay_ms: how long a changed block may wait for the card (the most lost at a power cut)
static void read_write_delay(disk_t *d, const char *section) {
    char v[16];
    uint32_t ms;
    if (!config_get(section, "write_delay_ms", v, sizeof(v)) || !v[0]) return;
    if (config_num(v, WRITE_DELAY_MAX, &ms) && ms >= WRITE_DELAY_MIN) d->write_delay = ms;
    else config_problem("DPI.INI [%s] write_delay_ms=%s: %u to %u ms, %u kept", section, v, WRITE_DELAY_MIN,
                        WRITE_DELAY_MAX, WRITE_DELAY_MS);
}

bool ramdisk_init(const char *section, int n) {
    static char v[64];
    uint32_t b;
    if (!config_get(section, "type", v, sizeof(v)) || n_zrd >= CARD_MAX) return false;
    bool zrmd = !strcasecmp(v, "ZRMD-1");
    if (!zrmd && strcasecmp(v, "ZRD-1V")) {
        config_problem("DPI.INI [%s] type=%s: ZRD-1V or ZRMD-1, card off", section, v);
        return false;
    }
    uint8_t base = n ? 0x64 : 0x60;
    if (config_get(section, "base", v, sizeof(v))) {
        if (config_num(v, 0xFC, &b) && (b & 3) == 0) base = (uint8_t)b;
        else config_problem("DPI.INI [%s] base=%s: a multiple of 4, %02Xh kept", section, v, base);
    }
    if (n_zrd && base == zrd[0]->base) {
        config_problem("DPI.INI [%s] base=%02Xh: the first RAM disk is there, card off", section, base);
        return false;
    }
    bool ro = config_get(section, "readonly", v, sizeof(v)) && v[0] == '1';
    if (n) snprintf(v, sizeof(v), "/RAMDISK/RD%d.BIN", n + 1);
    else snprintf(v, sizeof(v), "/RAMDISK/RD.BIN");
    static char image[64];
    snprintf(image, sizeof(image), "%s", v);
    config_get(section, "image", image, sizeof(image));
    disk_t *d = new_disk(zrmd ? "ZRMD-1" : "ZRD-1V", ZRD_NBLK, image, ro);
    if (!d) {
        config_problem("%s: no RAM in the pool ('mem'), card off", zrmd ? "ZRMD-1" : "ZRD-1V");
        return false;
    }
    if (!d->open_) {
        config_problem("RAM disk: no image %s, card off", d->path);
        return false;
    }
    d->zrmd = zrmd;
    d->base = base;
    read_write_delay(d, section);
    d->write_enable = 0x0F;
    if (zrmd && config_get(section, "write_enable", v, sizeof(v)) && strlen(v) == 4) {
        d->write_enable = 0;
        for (int i = 0; i < 4; i++) if (v[i] == '1') d->write_enable |= (uint8_t)(1u << i);
    }
    if (n) snprintf(d->name, sizeof(d->name), "%s #%d", zrmd ? "ZRMD-1" : "ZRD-1V", n + 1);
    else snprintf(d->name, sizeof(d->name), "%s", zrmd ? "ZRMD-1" : "ZRD-1V");
    d->idx = n_disk;
    disk[n_disk++] = d;
    zrd[n_zrd++] = d;
    snprintf(d->tag, sizeof(d->tag), "%s %02Xh", zrmd ? "ZRMD-1" : "ZRD-1V", base);
    warm_keep(d->tag, sizeof(d->addr), keep_save[d->idx], keep_restore[d->idx]);
    // ZRMD-1: only the data port reads (61h-63h are not readable: nothing answers); ZRD-1V: all four
    devio_map(base, base, rd_read, rd_write, DEVIO_WRITE_WAIT | DEVIO_WRITE_ORDER);
    devio_map((uint8_t)(base + 1), (uint8_t)(base + 3), zrmd ? NULL : rd_read, rd_write,
              DEVIO_WRITE_WAIT | DEVIO_WRITE_ORDER);
    config_log("%s RAM disk on %02Xh-%02Xh, %s (%lu KB)%s", d->name, base, base + 3, d->path,
               (unsigned long)(d->nblk * BLK / 1024), ro ? ", read only" : "");
    return true;
}

void ramdisk_mute(uint8_t base, bool on) {
    for (int i = 0; i < n_zrd; i++) {
        if (zrd[i]->base == base) zrd[i]->muted = on;
    }
}

// the cache for the console: blocks of disk d in it, and how many are changed
static void cache_count(disk_t *d, int *used, int *dirty) {
    *used = *dirty = 0;
    for (int s = 0; s < pool_pages; s++) {
        if (slot_blk[s] < 0 || ID_DISK(slot_blk[s]) != d->idx) continue;
        (*used)++;
        if (slot_gen[s] != slot_saved[s]) (*dirty)++;
    }
}

void ramdisk_print(void) {
    for (int i = 0; i < n_zrd; i++) {
        disk_t *d = zrd[i];
        int used, dirty, slots = pool_cache_pages();
        cache_count(d, &used, &dirty);
        sh_head(d->name, "%02Xh-%02Xh, emulated", d->base, d->base + 3);
        sh_line("image", "%s%s", sh_path(d->path), away ? ", the SD card is on the PC" : "");
        if (dirty) sh_line("cache", "%d of %d blocks, %d changed (not on the SD card yet)", used, slots, dirty);
        else sh_line("cache", "%d of %d blocks, nothing to write", used, slots);
        sh_line("Z80", "%lu reads, %lu writes; all disks waited %lu times (%lu ms in all)", (unsigned long)d->reads,
                (unsigned long)d->writes, (unsigned long)misses, (unsigned long)(stall_us_total / 1000));
        if (load_errors || write_errors) {
            sh_line("errors", "%s%lu reads, %lu writes failed, the last FatFs %d%s", sh_red(), (unsigned long)load_errors,
                    (unsigned long)write_errors, last_error, sh_off());
        }
        if (sh_detail()) {
            sh_line("address", "%06lX (registers %02Xh-%02Xh)", (unsigned long)d->addr, d->base + 1, d->base + 3);
            sh_line("loads", "%lu (%lu ahead, max %lu us), %lu written back", (unsigned long)loads,
                    (unsigned long)ahead_loads, (unsigned long)load_us_max, (unsigned long)writebacks);
            sh_line("written", "%lu after %lu ms, %lu evicted, %lu flush, %lu for a card; f_sync %lu",
                    (unsigned long)wb_why[WB_DELAY], (unsigned long)d->write_delay, (unsigned long)wb_why[WB_EVICT],
                    (unsigned long)wb_why[WB_FLUSH], (unsigned long)wb_why[WB_TAKEN], (unsigned long)syncs);
            sh_line("evicted", "%lu unchanged (%lu instead of an older changed one), %lu changed; %s",
                    (unsigned long)evict_clean_n, (unsigned long)evict_preferred, (unsigned long)evict_dirty,
                    evict_clean ? "unchanged first" : "least recently used ('ramdisk evict')");
            if (evict_clean) sh_line("", "unchanged ones among the oldest 1/%d of the cache", evict_window);
            sh_line("misses", "%lu queued, %lu evicted, %lu never loaded; the longest wait %lu us",
                    (unsigned long)miss_queued, (unsigned long)miss_evicted, (unsigned long)miss_cold,
                    (unsigned long)stall_us_max);
            sh_line("main loop", "the longest pass %lu us", (unsigned long)poll_gap_max);
            uint32_t now_ms = to_ms_since_boot(get_absolute_time());
            sh_line("SD writes", "a block at most %lu us (%lu s ago), f_sync %lu us (%lu s ago); %lu took %lu ms or more",
                    (unsigned long)wb_us_max, (unsigned long)(wb_us_max ? (now_ms - wb_max_ms) / 1000u : 0),
                    (unsigned long)sync_us_max, (unsigned long)(sync_us_max ? (now_ms - sync_max_ms) / 1000u : 0),
                    (unsigned long)sd_slow, (unsigned long)(SD_SLOW_US / 1000u));
        }
    }
}

// ---- the content for the web and the console (common/rdhex.c), core 0: the ZRD on the port of zrd.c, else the
// first one ----

static disk_t *main_zrd(void) {
    for (int i = 0; i < n_zrd; i++) {
        if (zrd[i]->base == zrd_base()) return zrd[i];
    }
    return n_zrd ? zrd[0] : NULL;
}

bool ramdisk_on(void) {
    return n_zrd > 0;
}

uint8_t ramdisk_base(void) {
    disk_t *d = main_zrd();
    return d ? d->base : 0x60;
}

uint32_t ramdisk_size(void) {
    disk_t *d = main_zrd();
    return d ? d->nblk << BLK_SHIFT : 0;
}

const char *ramdisk_main_image(void) {
    disk_t *d = main_zrd();
    return d && d->open_ ? d->path : NULL;
}

bool ramdisk_writable(void) {
    disk_t *d = main_zrd();
    return d && d->open_ && !away && !d->readonly;
}

// bytes of the RAM disk as the Z80 sees them now: from the cache (also changes not on the SD card yet), else from
// the image; the count, < 0 = no image, the SD card is on the PC, a read error
int ramdisk_read(uint32_t a, uint8_t *buf, uint32_t n) {
    disk_t *d = main_zrd();
    uint32_t size = ramdisk_size();
    if (!d || !d->open_ || away || a >= size) return -1;
    if (n > size - a) n = size - a;
    for (uint32_t done = 0; done < n;) {
        uint32_t p = a + done, o = p & (BLK - 1), k = BLK - o;
        if (k > n - done) k = n - done;
        dpi_lock(&lock);
        int s = d->map[p >> BLK_SHIFT];
        if (s >= 0) memcpy(buf + done, pool_page(s) + o, k);
        dpi_unlock(&lock);
        if (s < 0) {                    // not in the cache: only core 0 loads blocks, so the image has it
            UINT br = 0;
            FRESULT fr = f_lseek(&d->fil, p);
            if (fr == FR_OK) fr = f_read(&d->fil, buf + done, k, &br);
            if (fr != FR_OK) {
                last_error = fr;
                sd_health_error("RAM disk read", fr);
                return -1;
            }
            if (br < k) memset(buf + done + br, 0xFF, k - br);
        }
        done += k;
    }
    return (int)n;
}

// bytes into the RAM disk (an upload): into the cache when the block is there (written back later as a write of
// the Z80), else straight into the image. Not for ZRMD-1 write_enable: that protects against the Z80 only.
// 0 = done, < 0 = read only, no image, beyond its end, an SD card error
int ramdisk_write(uint32_t a, const uint8_t *buf, uint32_t n) {
    disk_t *d = main_zrd();
    uint32_t size = ramdisk_size();
    if (!ramdisk_writable() || a >= size || n > size - a) return -1;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    for (uint32_t done = 0; done < n;) {
        uint32_t p = a + done, o = p & (BLK - 1), k = BLK - o;
        if (k > n - done) k = n - done;
        dpi_lock(&lock);
        int s = d->map[p >> BLK_SHIFT];
        if (s >= 0) {
            memcpy(pool_page(s) + o, buf + done, k);
            if (slot_gen[s] == slot_saved[s]) slot_wtime[s] = now;
            slot_gen[s]++;
        }
        dpi_unlock(&lock);
        if (s < 0) {
            UINT bw = 0;
            FRESULT fr = f_lseek(&d->fil, p);
            if (fr == FR_OK) fr = f_write(&d->fil, buf + done, k, &bw);
            if (fr != FR_OK || bw != k) {
                write_errors++;
                last_error = fr;
                sd_health_error("RAM disk write", fr);
                return -1;
            }
        }
        done += k;
    }
    return 0;
}

// ---- RMD-1 ----

bool rmd1_init(const char *section, int n) {
    static char v[64];
    uint32_t b, kb = 1024;
    if (!config_get(section, "type", v, sizeof(v)) || n_rmd >= CARD_MAX) return false;
    if (strcasecmp(v, "RMD-1") && strcasecmp(v, "RMD-1Z")) {
        config_problem("DPI.INI [%s] type=%s: RMD-1 or RMD-1Z, card off", section, v);
        return false;
    }
    uint8_t base = n ? 0x48 : 0x40;
    if (config_get(section, "base", v, sizeof(v))) {
        if (config_num(v, 0xF8, &b) && (b & 7) == 0) base = (uint8_t)b;
        else config_problem("DPI.INI [%s] base=%s: a multiple of 8, %02Xh kept", section, v, base);
    }
    if (n_rmd && base == rmd[0]->base) {
        config_problem("DPI.INI [%s] base=%02Xh: the first RMD-1 is there, card off", section, base);
        return false;
    }
    if (config_get(section, "size", v, sizeof(v))) {
        if (config_num(v, 1024, &b) && (b == 256 || b == 1024)) kb = b;
        else config_problem("DPI.INI [%s] size=%s: 256 (4164) or 1024 (41256) KB, 1024 kept", section, v);
    }
    snprintf(v, sizeof(v), "/RMD/RMD%02X.BIN", base);
    static char image[64];
    snprintf(image, sizeof(image), "%s", v);
    config_get(section, "image", image, sizeof(image));
    disk_t *d = new_disk("RMD-1", kb / 4, image, false);
    if (!d) {
        config_problem("RMD-1: no RAM in the pool ('mem'), card off");
        return false;
    }
    if (!d->open_) {
        config_problem("RMD-1: no image %s, card off", d->path);
        return false;
    }
    if (d->nblk < kb / 4) config_problem("RMD-1: %s is smaller than %lu KB, the rest reads FFh", d->path, (unsigned long)kb);
    d->rmd = true;
    d->base = base;
    read_write_delay(d, section);
    d->rowmask = kb == 256 ? 0x03 : 0x0F;   // 256 KB: D2, D3 of the row go nowhere (the rows mirror)
    if (n) snprintf(d->name, sizeof(d->name), "RMD-1 #%d", n + 1);
    else snprintf(d->name, sizeof(d->name), "RMD-1");
    d->idx = n_disk;
    disk[n_disk++] = d;
    rmd[n_rmd++] = d;
    snprintf(d->tag, sizeof(d->tag), "RMD-1 %02Xh", base);
    warm_keep(d->tag, 4, keep_save[d->idx], keep_restore[d->idx]);
    const unsigned f = DEVIO_WRITE_WAIT | DEVIO_WRITE_ORDER;
    devio_map(base, (uint8_t)(base + 1), NULL, rmd_write, f);
    devio_map((uint8_t)(base + 2), (uint8_t)(base + 2), rmd_read, rmd_write, f);
    devio_map((uint8_t)(base + 3), (uint8_t)(base + 3), NULL, rmd_write, f);
    devio_map((uint8_t)(base + 5), (uint8_t)(base + 5), NULL, rmd_write, f);
    config_log("%s RAM disk on %02Xh-%02Xh, %s (%lu KB)", d->name, base, base + 5, d->path, (unsigned long)kb);
    return true;
}

void rmd1_print(void) {
    for (int i = 0; i < n_rmd; i++) {
        disk_t *d = rmd[i];
        int used, dirty;
        cache_count(d, &used, &dirty);
        sh_head(d->name, "%02Xh-%02Xh, emulated, %lu KB", d->base, d->base + 5, (unsigned long)(d->nblk * BLK / 1024));
        sh_line("image", "%s%s", sh_path(d->path), away ? ", the SD card is on the PC" : "");
        if (dirty) sh_line("cache", "%d blocks (shared with the other RAM disks), %d changed (not on the SD card yet)",
                           used, dirty);
        else sh_line("cache", "%d blocks (shared with the other RAM disks), nothing to write", used);
        sh_line("Z80", "%lu reads, %lu writes", (unsigned long)d->reads, (unsigned long)d->writes);
        if (sh_detail()) {
            sh_line("address", "row %X, %04Xh (%05lX), latch %02Xh", d->row, d->raddr, (unsigned long)rm_full(d),
                    d->latch);
        }
    }
}

// the image open in disk n (ZRD pieces, then RMD pieces), NULL = none; the web marks it "in use"
const char *ramdisk_image(int n) {
    return n >= 0 && n < n_disk && disk[n]->open_ ? disk[n]->path : NULL;
}
