// RAM disk ZRMD-1 / ZRD-1V, see ramdisk.h.
//
// The cache: the pages of the RAM pool (pool.h) that no card took and no job borrowed, 4 KB each; a slot is a
// page of the pool. map[] finds the slot of a block in one step (core 1, the Z80 waits for each
// byte). Core 0 owns the file: it loads a block into a free slot (not visible to core 1 yet) and then publishes it
// in map[] under the lock; before a slot is reused it is taken out of map[] under the lock and written back if the
// Z80 changed it. Core 1 tells core 0 which block it waits for (miss) and which blocks the Z80 enters (touch ring);
// core 0 reads AHEAD blocks ahead of every touched block, so a stream (CP/M records, Bad Apple pages) finds its next
// block in the cache. Changed blocks go to the SD card 0.5 s after the last write, when evicted, or on a flush.
//
// RMD-1 (2026-10-17, DPI.INI [card.rmd]) shares the cache: its image has its own file, its blocks follow those of
// the ZRD in map[] (RMD_FIRST), so one cache serves both cards and neither costs RAM while it is off.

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
#include "ramdisk.h"
#include "sdhealth.h"
#include "shell.h"
#include "pool.h"

#define SECTION "card.zrd"
#define RMD_SECTION "card.rmd"
#define BLK_SHIFT 12
#define BLK (1u << BLK_SHIFT)
#define NBLK 1024                       // 4 MB
#define RMD_FIRST NBLK                  // the first block of the RMD-1 in map[]
#define RMD_NBLK 256                    // 1 MB
#define ALL (NBLK + RMD_NBLK)
#define SLOTS POOL_MAX_PAGES            // slot = page of the pool; pool_pages of them exist (until 2026-10-19 a
                                        // static 176 KB, of which the memory window of the DPI-1 borrowed 16 KB)
#define AHEAD 3                         // blocks read ahead of a stream
#define TOUCH 16
#define QUEUE 16
#define WRITE_DELAY_MS 500

static volatile int16_t map[ALL];       // block -> slot or -1 (written under the lock; core 1 also polls it)
static int16_t slot_blk[SLOTS];         // slot -> block or -1 (core 0; changed under the lock)
static uint32_t slot_use[SLOTS];        // last use (core 1 tick)
static volatile uint32_t slot_gen[SLOTS];       // incremented by every write (core 1)
static uint32_t slot_saved[SLOTS];      // generation that is on the SD card (core 0)
static volatile uint32_t slot_wtime[SLOTS];     // ms of the last write

static dpi_lock_t lock;
static bool on, zrmd, readonly;
static uint8_t base = 0x60;
static uint8_t write_enable = 0x0F;     // ZRMD-1 S1-S4: bit n = MB n writable
static uint32_t nblk;                   // blocks in the image
static volatile bool away;              // the SD card is lent to the PC
static FIL fil;
static bool open_;
static char path_[64];
static bool cache_ready;

// RMD-1: registers (core 1, the lock), its image (core 0)
static bool rm_on, rm_open;
static FIL rm_fil;
static char rm_path[64];
static uint32_t rm_nblk;                // blocks in its image (0 = off)
static uint8_t rm_base = 0x40, rm_rowmask = 0x0F, rm_row, rm_latch;
static uint16_t rm_addr;                // A0-A15: counts on with every access, no carry into the row
static volatile uint32_t rm_reads, rm_writes;

// registers and the core 1 side (lock)
static uint32_t addr;                   // A21..A0
static volatile uint32_t tick;          // use counter, incremented by both cores (under the lock)
static int last_blk = -1;
static volatile int32_t miss = -1;      // the block core 1 waits for
static volatile uint16_t touch[TOUCH];
static volatile uint32_t touch_head, touch_tail;

// core 0
static int16_t queue[QUEUE];
static int qn;

// statistics
static volatile uint32_t reads, writes, misses, stall_us_max, stall_us_total;
static uint32_t loads, ahead_loads, writebacks, load_us_max;
static uint32_t load_errors, write_errors;
static FRESULT last_error;
static bool load_failed;                // the block the Z80 waits for could not be read
static uint32_t miss_queued, miss_cold, miss_evicted, poll_gap_max, poll_last;   // why the Z80 had to wait
static uint8_t was_loaded[ALL / 8];     // blocks that have been in the cache: a miss on one was read ahead too early
                                        // or thrown out (the cache too small for the pattern)

// ---- core 1: the Z80 side ----

// a block of an image that is open (the ZRD below RMD_FIRST, the RMD-1 from it)
static inline bool __not_in_flash_func(blk_ok)(int b) {
    return b < RMD_FIRST ? (uint32_t)b < nblk : (uint32_t)(b - RMD_FIRST) < rm_nblk;
}

static void __not_in_flash_func(note_block)(int b) {
    if (b == last_blk) return;
    last_blk = b;
    if (touch_head - touch_tail < TOUCH) {
        touch[touch_head % TOUCH] = (uint16_t)b;
        touch_head++;
    }
}

// the slot of the byte at addr, waiting for core 0 when the block is not in the cache; -1 = no data (beyond the
// image, or the SD card is with the PC). Returns with the lock held.
static int __not_in_flash_func(slot_of)(uint32_t a) {
    int b = (int)(a >> BLK_SHIFT);
    uint32_t t0 = 0;
    for (;;) {
        dpi_lock(&lock);
        if (!blk_ok(b)) return -1;
        int s = map[b];
        if (s >= 0) {
            if (t0) {
                uint32_t d = time_us_32() - t0;
                stall_us_total += d;
                if (d > stall_us_max) stall_us_max = d;
            }
            return s;
        }
        if (away) return -1;
        if (!t0) {
            t0 = time_us_32();
            misses++;
        }
        miss = b;
        dpi_unlock(&lock);
        while (map[b] < 0 && !away) {   // core 0 loads it (the Z80 is in WAIT)
            if (miss < 0) miss = b;     // core 0 could not (an SD card error): ask again, it tries once more
            tight_loop_contents();
        }
    }
}

static inline void __not_in_flash_func(advance)(void) {
    addr = (addr & ~0xFFu) | ((addr + 1) & 0xFFu);      // A0-A7 only: no carry into A8
}

static uint8_t __not_in_flash_func(rd_read)(uint8_t port) {
    uint8_t r = port - base;
    if (r) {                            // ZRD-1V: nothing drives the bus, FFh is read and loaded into the register
        dpi_lock(&lock);
        if (r == 1) addr |= 0xFF;
        else if (r == 2) addr |= 0xFF00;
        else addr = (addr & 0xFFFF) | (0x3Fu << 16);
        dpi_unlock(&lock);
        return 0xFF;
    }
    uint32_t a = addr;
    int s = slot_of(a);
    uint8_t v = 0xFF;
    if (s >= 0) {
        v = pool_page(s)[a & (BLK - 1)];
        slot_use[s] = ++tick;
        note_block((int)(a >> BLK_SHIFT));
    }
    advance();
    reads++;
    dpi_unlock(&lock);
    return v;
}

static void __not_in_flash_func(rd_write)(uint8_t port, uint8_t d) {
    uint8_t r = port - base;
    if (r) {
        dpi_lock(&lock);
        if (r == 1) addr = (addr & ~0xFFu) | d;
        else if (r == 2) addr = (addr & ~0xFF00u) | ((uint32_t)d << 8);
        else addr = (addr & 0xFFFF) | ((uint32_t)(d & 0x3F) << 16);
        dpi_unlock(&lock);
        return;
    }
    uint32_t a = addr;
    bool allowed = !readonly && (!zrmd || (write_enable >> (a >> 20) & 1));
    int s = -1;
    if (allowed) s = slot_of(a);        // returns with the lock held
    else dpi_lock(&lock);
    if (s >= 0) {
        pool_page(s)[a & (BLK - 1)] = d;
        slot_use[s] = ++tick;
        slot_gen[s]++;
        slot_wtime[s] = to_ms_since_boot(get_absolute_time());
        note_block((int)(a >> BLK_SHIFT));
    }
    advance();
    writes++;
    dpi_unlock(&lock);
}

// RMD-1 (SAPIemu docs/desky/RMD-1.md, decoder PROM of the manual): base+0 row (A16-A19; 256 KB: A16, A17),
// base+1 A8-A15 with A0-A7 = 00h, base+5 the same with 80h, base+3 "prepare read" (the latch takes the byte, the
// address counts on), base+2 data: a read gives the latch and fetches the next byte, a write stores the byte.
// Only base+2 drives the bus on a read.
static inline uint32_t __not_in_flash_func(rm_full)(void) {
    return (uint32_t)(rm_row & rm_rowmask) << 16 | rm_addr;
}

static void __not_in_flash_func(rm_fetch)(void) {      // latch = the byte at the address, the address + 1
    uint32_t a = rm_full();
    int b = RMD_FIRST + (int)(a >> BLK_SHIFT);
    int s = slot_of((uint32_t)b << BLK_SHIFT);          // returns with the lock held
    rm_latch = s >= 0 ? pool_page(s)[a & (BLK - 1)] : 0xFF;
    if (s >= 0) {
        slot_use[s] = ++tick;
        note_block(b);
    }
    rm_addr++;
    dpi_unlock(&lock);
}

static uint8_t __not_in_flash_func(rmd_read)(uint8_t port) {
    (void)port;
    uint8_t v = rm_latch;
    rm_fetch();
    rm_reads++;
    return v;
}

static void __not_in_flash_func(rmd_write)(uint8_t port, uint8_t d) {
    switch ((uint8_t)(port - rm_base)) {
    case 0: rm_row = d & 0x0F; return;
    case 1: rm_addr = (uint16_t)(d << 8); return;
    case 5: rm_addr = (uint16_t)(d << 8 | 0x80); return;
    case 3: rm_fetch(); return;
    default: break;
    }
    uint32_t a = rm_full();
    int b = RMD_FIRST + (int)(a >> BLK_SHIFT);
    int s = slot_of((uint32_t)b << BLK_SHIFT);
    if (s >= 0) {
        pool_page(s)[a & (BLK - 1)] = d;
        slot_use[s] = ++tick;
        slot_gen[s]++;
        slot_wtime[s] = to_ms_since_boot(get_absolute_time());
        note_block(b);
    }
    rm_addr++;
    rm_writes++;
    dpi_unlock(&lock);
}

// ---- core 0: the image ----

// the file of a block and where in it
static FIL *file_of(int b, FSIZE_t *off) {
    if (b < RMD_FIRST) {
        *off = (FSIZE_t)b << BLK_SHIFT;
        return &fil;
    }
    *off = (FSIZE_t)(b - RMD_FIRST) << BLK_SHIFT;
    return &rm_fil;
}

static bool write_back(int s) {
    uint32_t gen = slot_gen[s];
    if (gen == slot_saved[s] || slot_blk[s] < 0 || (slot_blk[s] < RMD_FIRST && readonly)) return true;
    UINT bw;
    FSIZE_t off;
    FIL *f = file_of(slot_blk[s], &off);
    FRESULT fr = f_lseek(f, off);
    if (fr == FR_OK) fr = f_write(f, pool_page(s), BLK, &bw);
    if (fr != FR_OK || bw != BLK) {
        write_errors++;
        last_error = fr;
        sd_health_error("RAM disk write", fr);
        return false;
    }
    slot_saved[s] = gen;                // a write meanwhile leaves it changed: written again later
    writebacks++;
    return true;
}

// The least recently used slot. The age is taken with a sign: core 1 moves tick on all the time, and a slot it
// has just used may be newer than the tick read here; as unsigned that "-1" was the oldest of all, and the block
// the Z80 was reading (or the one just read ahead) was thrown out (measured 2026-10-15: 1 miss in 6 blocks).
static int victim(void) {
    int best = -1;
    uint32_t oldest = 0, now = tick;
    for (int s = 0; s < pool_pages; s++) {
        if (!pool_is_cache(s)) continue;    // a card took it, or a job borrowed it (pool.h)
        if (slot_blk[s] < 0) return s;
        int32_t d = (int32_t)(now - slot_use[s]);
        uint32_t age = d > 0 ? (uint32_t)d : 0;
        if (best < 0 || age > oldest) {
            best = s;
            oldest = age;
        }
    }
    return best;
}

static bool load(int b, bool ahead) {
    if (map[b] >= 0 || !(b < RMD_FIRST ? open_ : rm_open)) return true;
    int s = victim();
    if (s < 0) return false;            // no page for the cache (pool.h keeps at least POOL_LEND_MIN)
    if (slot_blk[s] >= 0) {
        dpi_lock(&lock);                // out of sight of core 1 first, then the old content goes to the card
        map[slot_blk[s]] = -1;
        dpi_unlock(&lock);
        write_back(s);
        slot_blk[s] = -1;
    }
    uint32_t t = time_us_32();
    UINT br = 0;
    FSIZE_t off;
    FIL *f = file_of(b, &off);
    FRESULT fr = f_lseek(f, off);
    if (fr == FR_OK) fr = f_read(f, pool_page(s), BLK, &br);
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
    was_loaded[b >> 3] |= (uint8_t)(1u << (b & 7));
    if (ahead) ahead_loads++;
    dpi_lock(&lock);
    slot_blk[s] = (int16_t)b;
    slot_gen[s] = slot_saved[s] = 0;
    slot_use[s] = ++tick;
    map[b] = (int16_t)s;
    dpi_unlock(&lock);
    return true;
}

static void enqueue(int b) {
    if (b < 0 || !blk_ok(b) || map[b] >= 0) return;
    for (int i = 0; i < qn; i++) if (queue[i] == b) return;
    if (qn < QUEUE) queue[qn++] = (int16_t)b;
}

void ramdisk_poll(void) {
    if (away || (!open_ && !rm_open)) return;
    uint32_t now_us = time_us_32();
    if (poll_last && now_us - poll_last > poll_gap_max) poll_gap_max = now_us - poll_last;
    poll_last = now_us;
    int32_t m = miss;
    static uint32_t retry_at;           // after an SD card error: not in every pass (the card's time-outs would
    if (m >= 0 && (!load_failed || (int32_t)(now_us - retry_at) >= 0)) {   // starve USB and the rest of the loop)
        bool queued = false;
        for (int i = 0; i < qn; i++) if (queue[i] == m) queued = true;
        if (queued) miss_queued++;
        else if (was_loaded[m >> 3] & (1u << (m & 7))) miss_evicted++;
        else miss_cold++;
        load(m, false);
        load_failed = map[m] < 0;
        if (load_failed && sd_health_recover_now()) {   // the card restarted: at once, the Z80 is in WAIT and
            load(m, false);                             // the devio watchdog answers FFh after 50 ms
            load_failed = map[m] < 0;
        }
        if (load_failed) retry_at = now_us + 100000u;   // it stays asked for, tried again in 100 ms
        else if (miss == m) miss = -1;
    }
    if (load_failed) return;            // no read-ahead or write-back while the card fails
    while (touch_tail != touch_head) {  // the Z80 entered a block: read ahead of it
        int b = touch[touch_tail % TOUCH];
        touch_tail++;
        for (int k = 1; k <= AHEAD; k++) enqueue(b + k);
    }
    if (qn && miss < 0) {               // one block per pass, so a miss never waits long
        int b = queue[0];
        memmove(queue, queue + 1, (size_t)(--qn) * sizeof(queue[0]));
        if (map[b] < 0) load(b, true);
    }
    uint32_t now = to_ms_since_boot(get_absolute_time());
    for (int s = 0; s < pool_pages && miss < 0; s++) {  // changed blocks, some time after the last write
        if (slot_blk[s] >= 0 && slot_gen[s] != slot_saved[s] && now - slot_wtime[s] > WRITE_DELAY_MS) {
            FSIZE_t off;
            FIL *f = file_of(slot_blk[s], &off);
            write_back(s);
            f_sync(f);
            break;
        }
    }
}

void ramdisk_flush(void) {
    if (!open_ && !rm_open) return;
    for (int s = 0; s < pool_pages; s++) write_back(s);
    if (open_) f_sync(&fil);
    if (rm_open) f_sync(&rm_fil);
}

// over a restart of the DPI (warm.h): the address the Z80 set
static void keep_save(void *buf) {
    dpi_lock(&lock);
    memcpy(buf, &addr, sizeof(addr));
    dpi_unlock(&lock);
}

static void keep_restore(const void *buf) {
    memcpy(&addr, buf, sizeof(addr));
    addr &= 0x3FFFFF;
}

void ramdisk_reset(void) {
    if (!on) return;
    if (zrmd) {                         // ZRMD-1: /RES clears the A16-A21 latch; ZRD-1V keeps everything
        dpi_lock(&lock);
        addr &= 0xFFFF;
        dpi_unlock(&lock);
    }
}

static void drop_cache(void) {
    dpi_lock(&lock);
    for (int b = 0; b < ALL; b++) map[b] = -1;
    dpi_unlock(&lock);
    for (int s = 0; s < pool_pages; s++) {
        slot_blk[s] = -1;
        slot_gen[s] = slot_saved[s] = 0;
    }
    qn = 0;
}

void ramdisk_sd_leaving(void) {
    if (!on && !rm_on) return;
    ramdisk_flush();
    away = true;                        // the Z80 reads FFh, writes are lost, while the PC has the card
    if (open_) {
        f_close(&fil);
        open_ = false;
    }
    if (rm_open) {
        f_close(&rm_fil);
        rm_open = false;
    }
}

void ramdisk_sd_back(void) {
    if (!on && !rm_on) return;
    drop_cache();                       // the PC may have changed the image
    if (on) {
        open_ = f_open(&fil, path_, readonly ? FA_READ : (FA_READ | FA_WRITE)) == FR_OK;
        if (!open_) config_problem("RAM disk: %s cannot be opened again", path_);
    }
    if (rm_on) {
        rm_open = f_open(&rm_fil, rm_path, FA_READ | FA_WRITE) == FR_OK;
        if (!rm_open) config_problem("RMD-1: %s cannot be opened again", rm_path);
    }
    away = false;
}

// ---- configuration ----

// the cache, once for both cards
static void cache_init(void) {
    if (cache_ready) return;
    for (int b = 0; b < ALL; b++) map[b] = -1;
    for (int s = 0; s < SLOTS; s++) slot_blk[s] = -1;
    cache_ready = true;
}

bool ramdisk_page_taken(int s) {
    cache_init();
    int b = slot_blk[s];
    if (b < 0) return true;
    dpi_lock(&lock);                    // out of sight of core 1, then its content back to the card
    map[b] = -1;
    dpi_unlock(&lock);
    if (!write_back(s)) {               // the SD card failed: the block stays in the cache
        dpi_lock(&lock);
        map[b] = (int16_t)s;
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

bool ramdisk_init(void) {
    static char v[64];
    uint32_t n;
    if (!config_get(SECTION, "type", v, sizeof(v))) return false;
    if (!strcasecmp(v, "ZRMD-1")) zrmd = true;
    else if (strcasecmp(v, "ZRD-1V")) {
        config_problem("DPI.INI [" SECTION "] type=%s: ZRD-1V or ZRMD-1, card off", v);
        return false;
    }
    if (config_get(SECTION, "base", v, sizeof(v))) {
        if (config_num(v, 0xFC, &n) && (n & 3) == 0) base = (uint8_t)n;
        else config_problem("DPI.INI [" SECTION "] base=%s: a multiple of 4, 60h kept", v);
    }
    static char tag[24];
    snprintf(tag, sizeof(tag), "%s %02Xh", zrmd ? "ZRMD-1" : "ZRD-1V", base);
    warm_keep(tag, sizeof(addr), keep_save, keep_restore);
    strcpy(v, "/RAMDISK/RD.BIN");
    config_get(SECTION, "image", v, sizeof(v));
    snprintf(path_, sizeof(path_), "0:/%s", v[0] == '/' ? v + 1 : v);
    if (config_get(SECTION, "readonly", v, sizeof(v))) readonly = v[0] == '1';
    if (zrmd && config_get(SECTION, "write_enable", v, sizeof(v)) && strlen(v) == 4) {
        write_enable = 0;
        for (int i = 0; i < 4; i++) if (v[i] == '1') write_enable |= (uint8_t)(1u << i);
    }
    cache_init();

    FILINFO fi;
    if (f_stat(path_, &fi) != FR_OK) {
        uint32_t t = to_ms_since_boot(get_absolute_time());
        FRESULT fr = create_image(&fil, path_, NBLK);
        config_log("RAM disk: created %s, 4 MB of E5h (%lu ms, FatFs %d)", path_,
                   (unsigned long)(to_ms_since_boot(get_absolute_time()) - t), fr);
    }
    open_ = f_open(&fil, path_, readonly ? FA_READ : (FA_READ | FA_WRITE)) == FR_OK;
    sd_health_track(&fil);              // after a recovery of the card the image goes on (sdhealth.h)
    if (!open_) {
        config_problem("RAM disk: no image %s, card off", path_);
        return false;
    }
    nblk = (uint32_t)((f_size(&fil) + BLK - 1) >> BLK_SHIFT);
    if (nblk > NBLK) nblk = NBLK;
    on = true;
    // ZRMD-1: only the data port reads (61h-63h are not readable: nothing answers); ZRD-1V: all four
    devio_map(base, base, rd_read, rd_write, DEVIO_WRITE_WAIT);
    devio_map((uint8_t)(base + 1), (uint8_t)(base + 3), zrmd ? NULL : rd_read, rd_write, DEVIO_WRITE_WAIT);
    config_log("%s RAM disk on %02Xh-%02Xh, %s (%lu KB)%s", zrmd ? "ZRMD-1" : "ZRD-1V", base, base + 3, path_,
               (unsigned long)(nblk * BLK / 1024), readonly ? ", read only" : "");
    return true;
}

bool ramdisk_on(void) {
    return on;
}

uint8_t ramdisk_base(void) {
    return base;
}

void ramdisk_print(void) {
    if (!on) return;
    int used = 0, dirty = 0;
    for (int s = 0; s < pool_pages; s++) {
        if (slot_blk[s] >= 0 && slot_blk[s] < RMD_FIRST) used++;
        if (slot_blk[s] >= 0 && slot_blk[s] < RMD_FIRST && slot_gen[s] != slot_saved[s]) dirty++;
    }
    sh_head(zrmd ? "ZRMD-1" : "ZRD-1V", "%02Xh-%02Xh, emulated", base, base + 3);
    sh_line("image", "%s%s", sh_path(path_), away ? ", the SD card is on the PC" : "");
    int slots = pool_cache_pages();
    if (dirty) sh_line("cache", "%d of %d blocks, %d changed (not on the SD card yet)", used, slots, dirty);
    else sh_line("cache", "%d of %d blocks, nothing to write", used, slots);
    sh_line("Z80", "%lu reads, %lu writes, waited %lu times (%lu ms in all)", (unsigned long)reads,
            (unsigned long)writes, (unsigned long)misses, (unsigned long)(stall_us_total / 1000));
    if (load_errors || write_errors) {
        sh_line("errors", "%s%lu reads, %lu writes failed, the last FatFs %d%s", sh_red(), (unsigned long)load_errors,
                (unsigned long)write_errors, last_error, sh_off());
    }
    if (sh_detail()) {
        sh_line("address", "%06lX (registers 61h-63h)", (unsigned long)addr);
        sh_line("loads", "%lu (%lu ahead, max %lu us), %lu written back", (unsigned long)loads,
                (unsigned long)ahead_loads, (unsigned long)load_us_max, (unsigned long)writebacks);
        sh_line("misses", "%lu queued, %lu evicted, %lu never loaded; the longest wait %lu us", (unsigned long)miss_queued,
                (unsigned long)miss_evicted, (unsigned long)miss_cold, (unsigned long)stall_us_max);
        sh_line("main loop", "the longest pass %lu us", (unsigned long)poll_gap_max);
    }
}

// ---- the content for the web and the console (common/rdhex.c), core 0 ----

uint32_t ramdisk_size(void) {
    return on ? nblk << BLK_SHIFT : 0;
}

bool ramdisk_writable(void) {
    return on && open_ && !away && !readonly;
}

// bytes of the RAM disk as the Z80 sees them now: from the cache (also changes not on the SD card yet), else from
// the image; the count, < 0 = no image, the SD card is on the PC, a read error
int ramdisk_read(uint32_t a, uint8_t *buf, uint32_t n) {
    uint32_t size = ramdisk_size();
    if (!open_ || away || a >= size) return -1;
    if (n > size - a) n = size - a;
    for (uint32_t done = 0; done < n;) {
        uint32_t p = a + done, o = p & (BLK - 1), k = BLK - o;
        if (k > n - done) k = n - done;
        dpi_lock(&lock);
        int s = map[p >> BLK_SHIFT];
        if (s >= 0) memcpy(buf + done, pool_page(s) + o, k);
        dpi_unlock(&lock);
        if (s < 0) {                    // not in the cache: only core 0 loads blocks, so the image has it
            UINT br = 0;
            FRESULT fr = f_lseek(&fil, p);
            if (fr == FR_OK) fr = f_read(&fil, buf + done, k, &br);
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
    uint32_t size = ramdisk_size();
    if (!ramdisk_writable() || a >= size || n > size - a) return -1;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    for (uint32_t done = 0; done < n;) {
        uint32_t p = a + done, o = p & (BLK - 1), k = BLK - o;
        if (k > n - done) k = n - done;
        dpi_lock(&lock);
        int s = map[p >> BLK_SHIFT];
        if (s >= 0) {
            memcpy(pool_page(s) + o, buf + done, k);
            slot_gen[s]++;
            slot_wtime[s] = now;
        }
        dpi_unlock(&lock);
        if (s < 0) {
            UINT bw = 0;
            FRESULT fr = f_lseek(&fil, p);
            if (fr == FR_OK) fr = f_write(&fil, buf + done, k, &bw);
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

static void rmd_keep_save(void *buf) {
    uint8_t *p = buf;
    dpi_lock(&lock);
    p[0] = rm_row;
    p[1] = (uint8_t)rm_addr;
    p[2] = (uint8_t)(rm_addr >> 8);
    p[3] = rm_latch;
    dpi_unlock(&lock);
}

static void rmd_keep_restore(const void *buf) {
    const uint8_t *p = buf;
    rm_row = p[0] & 0x0F;
    rm_addr = (uint16_t)(p[1] | p[2] << 8);
    rm_latch = p[3];
}

bool rmd1_init(void) {
    static char v[64];
    uint32_t n, kb = 1024;
    if (!config_get(RMD_SECTION, "type", v, sizeof(v))) return false;
    if (strcasecmp(v, "RMD-1") && strcasecmp(v, "RMD-1Z")) {
        config_problem("DPI.INI [" RMD_SECTION "] type=%s: RMD-1 or RMD-1Z, card off", v);
        return false;
    }
    if (config_get(RMD_SECTION, "base", v, sizeof(v))) {
        if (config_num(v, 0xF8, &n) && (n & 7) == 0) rm_base = (uint8_t)n;
        else config_problem("DPI.INI [" RMD_SECTION "] base=%s: a multiple of 8, 40h kept", v);
    }
    if (config_get(RMD_SECTION, "size", v, sizeof(v))) {
        if (config_num(v, 1024, &n) && (n == 256 || n == 1024)) kb = n;
        else config_problem("DPI.INI [" RMD_SECTION "] size=%s: 256 (4164) or 1024 (41256) KB, 1024 kept", v);
    }
    rm_rowmask = kb == 256 ? 0x03 : 0x0F;   // 256 KB: D2, D3 of the row go nowhere (the rows mirror)
    static char tag[16];
    snprintf(tag, sizeof(tag), "RMD-1 %02Xh", rm_base);
    warm_keep(tag, 4, rmd_keep_save, rmd_keep_restore);
    snprintf(v, sizeof(v), "/RMD/RMD%02X.BIN", rm_base);
    config_get(RMD_SECTION, "image", v, sizeof(v));
    snprintf(rm_path, sizeof(rm_path), "0:/%s", v[0] == '/' ? v + 1 : v);
    cache_init();
    FILINFO fi;
    if (f_stat(rm_path, &fi) != FR_OK) {
        FRESULT fr = create_image(&rm_fil, rm_path, kb / 4);
        config_log("RMD-1: created %s, %lu KB of E5h (FatFs %d)", rm_path, (unsigned long)kb, fr);
    }
    rm_open = f_open(&rm_fil, rm_path, FA_READ | FA_WRITE) == FR_OK;
    sd_health_track(&rm_fil);
    if (!rm_open) {
        config_problem("RMD-1: no image %s, card off", rm_path);
        return false;
    }
    uint32_t blocks = (uint32_t)(f_size(&rm_fil) >> BLK_SHIFT);
    if (blocks < kb / 4) config_problem("RMD-1: %s is smaller than %lu KB, the rest reads FFh", rm_path, (unsigned long)kb);
    rm_nblk = blocks < kb / 4 ? blocks : kb / 4;
    rm_on = true;
    devio_map(rm_base, (uint8_t)(rm_base + 1), NULL, rmd_write, DEVIO_WRITE_WAIT);
    devio_map((uint8_t)(rm_base + 2), (uint8_t)(rm_base + 2), rmd_read, rmd_write, DEVIO_WRITE_WAIT);
    devio_map((uint8_t)(rm_base + 3), (uint8_t)(rm_base + 3), NULL, rmd_write, DEVIO_WRITE_WAIT);
    devio_map((uint8_t)(rm_base + 5), (uint8_t)(rm_base + 5), NULL, rmd_write, DEVIO_WRITE_WAIT);
    config_log("RMD-1 RAM disk on %02Xh-%02Xh, %s (%lu KB)", rm_base, rm_base + 5, rm_path, (unsigned long)kb);
    return true;
}

bool rmd1_on(void) {
    return rm_on;
}

void rmd1_print(void) {
    if (!rm_on) return;
    int used = 0, dirty = 0;
    for (int s = 0; s < pool_pages; s++) {
        if (slot_blk[s] >= RMD_FIRST) used++;
        if (slot_blk[s] >= RMD_FIRST && slot_gen[s] != slot_saved[s]) dirty++;
    }
    sh_head("RMD-1", "%02Xh-%02Xh, emulated, %lu KB", rm_base, rm_base + 5, (unsigned long)(rm_nblk * BLK / 1024));
    sh_line("image", "%s%s", sh_path(rm_path), away ? ", the SD card is on the PC" : "");
    if (dirty) sh_line("cache", "%d blocks (shared with the ZRD), %d changed (not on the SD card yet)", used, dirty);
    else sh_line("cache", "%d blocks (shared with the ZRD), nothing to write", used);
    sh_line("Z80", "%lu reads, %lu writes", (unsigned long)rm_reads, (unsigned long)rm_writes);
    if (sh_detail()) {
        sh_line("address", "row %X, %04Xh (%05lX), latch %02Xh", rm_row, rm_addr, (unsigned long)rm_full(), rm_latch);
    }
}

const char *rmd1_image(void) {
    return rm_open ? rm_path : NULL;
}

// the image open in it (as given when mounted), NULL = none; the web marks it "in use" (firmware/web_api.c)
const char *ramdisk_image(void) {
    return open_ ? path_ : NULL;
}
