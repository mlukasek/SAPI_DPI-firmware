// RAM disk ZRMD-1 / ZRD-1V, see ramdisk.h.
//
// The cache: SLOTS blocks of 4 KB. map[] finds the slot of a block in one step (core 1, the Z80 waits for each
// byte). Core 0 owns the file: it loads a block into a free slot (not visible to core 1 yet) and then publishes it
// in map[] under the lock; before a slot is reused it is taken out of map[] under the lock and written back if the
// Z80 changed it. Core 1 tells core 0 which block it waits for (miss) and which blocks the Z80 enters (touch ring);
// core 0 reads AHEAD blocks ahead of every touched block, so a stream (CP/M records, Bad Apple pages) finds its next
// block in the cache. Changed blocks go to the SD card 0.5 s after the last write, when evicted, or on a flush.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "ff.h"
#include "devio.h"
#include "dpi_lock.h"
#include "warm.h"
#include "config.h"
#include "ramdisk.h"
#include "sdhealth.h"
#include "shell.h"

#define SECTION "card.zrd"
#define BLK_SHIFT 12
#define BLK (1u << BLK_SHIFT)
#define NBLK 1024                       // 4 MB
#define SLOTS 48                        // 192 KB of RAM
#define AHEAD 3                         // blocks read ahead of a stream
#define TOUCH 16
#define QUEUE 16
#define WRITE_DELAY_MS 500

static uint8_t data[SLOTS][BLK];
static volatile int16_t map[NBLK];      // block -> slot or -1 (written under the lock; core 1 also polls it)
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
static uint8_t was_loaded[NBLK / 8];    // blocks that have been in the cache: a miss on one was read ahead too early
                                        // or thrown out (the cache too small for the pattern)

// ---- core 1: the Z80 side ----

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
        if ((uint32_t)b >= nblk) return -1;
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
        v = data[s][a & (BLK - 1)];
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
        data[s][a & (BLK - 1)] = d;
        slot_use[s] = ++tick;
        slot_gen[s]++;
        slot_wtime[s] = to_ms_since_boot(get_absolute_time());
        note_block((int)(a >> BLK_SHIFT));
    }
    advance();
    writes++;
    dpi_unlock(&lock);
}

// ---- core 0: the image ----

static bool write_back(int s) {
    uint32_t gen = slot_gen[s];
    if (gen == slot_saved[s] || slot_blk[s] < 0 || readonly) return true;
    UINT bw;
    FRESULT fr = f_lseek(&fil, (FSIZE_t)slot_blk[s] << BLK_SHIFT);
    if (fr == FR_OK) fr = f_write(&fil, data[s], BLK, &bw);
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
    for (int s = 0; s < SLOTS; s++) {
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
    if (map[b] >= 0 || !open_) return true;
    int s = victim();
    if (slot_blk[s] >= 0) {
        dpi_lock(&lock);                // out of sight of core 1 first, then the old content goes to the card
        map[slot_blk[s]] = -1;
        dpi_unlock(&lock);
        write_back(s);
        slot_blk[s] = -1;
    }
    uint32_t t = time_us_32();
    UINT br = 0;
    FRESULT fr = f_lseek(&fil, (FSIZE_t)b << BLK_SHIFT);
    if (fr == FR_OK) fr = f_read(&fil, data[s], BLK, &br);
    if (fr != FR_OK) {
        load_errors++;
        last_error = fr;
        sd_health_error("RAM disk read", fr);
        return false;
    }
    if (br < BLK) memset(data[s] + br, 0xFF, BLK - br);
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
    if (b < 0 || (uint32_t)b >= nblk || map[b] >= 0) return;
    for (int i = 0; i < qn; i++) if (queue[i] == b) return;
    if (qn < QUEUE) queue[qn++] = (int16_t)b;
}

void ramdisk_poll(void) {
    if (!on || away || !open_) return;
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
    for (int s = 0; s < SLOTS && miss < 0; s++) {       // changed blocks, some time after the last write
        if (slot_blk[s] >= 0 && slot_gen[s] != slot_saved[s] && now - slot_wtime[s] > WRITE_DELAY_MS) {
            write_back(s);
            f_sync(&fil);
            break;
        }
    }
}

void ramdisk_flush(void) {
    if (!on || !open_) return;
    for (int s = 0; s < SLOTS; s++) write_back(s);
    f_sync(&fil);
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
    for (int b = 0; b < NBLK; b++) map[b] = -1;
    dpi_unlock(&lock);
    for (int s = 0; s < SLOTS; s++) {
        slot_blk[s] = -1;
        slot_gen[s] = slot_saved[s] = 0;
    }
    qn = 0;
}

void ramdisk_sd_leaving(void) {
    if (!on) return;
    ramdisk_flush();
    away = true;                        // the Z80 reads FFh, writes are lost, while the PC has the card
    if (open_) {
        f_close(&fil);
        open_ = false;
    }
}

void ramdisk_sd_back(void) {
    if (!on) return;
    drop_cache();                       // the PC may have changed the image
    open_ = f_open(&fil, path_, readonly ? FA_READ : (FA_READ | FA_WRITE)) == FR_OK;
    away = false;
    if (!open_) config_problem("RAM disk: %s cannot be opened again", path_);
}

// ---- configuration ----

static FRESULT create_image(void) {
    static uint8_t e5[BLK];
    memset(e5, 0xE5, sizeof(e5));
    FRESULT fr = f_open(&fil, path_, FA_WRITE | FA_CREATE_NEW);
    if (fr == FR_NO_PATH) {
        char dir[64];
        strcpy(dir, path_);
        char *sl = strrchr(dir, '/');
        if (sl) *sl = 0;
        f_mkdir(dir);
        fr = f_open(&fil, path_, FA_WRITE | FA_CREATE_NEW);
    }
    if (fr != FR_OK) return fr;
    f_expand(&fil, (FSIZE_t)NBLK << BLK_SHIFT, 1);
    for (int b = 0; b < NBLK && fr == FR_OK; b++) {
        UINT bw;
        fr = f_write(&fil, e5, BLK, &bw);
    }
    f_close(&fil);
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
    for (int b = 0; b < NBLK; b++) map[b] = -1;
    for (int s = 0; s < SLOTS; s++) slot_blk[s] = -1;

    FILINFO fi;
    if (f_stat(path_, &fi) != FR_OK) {
        uint32_t t = to_ms_since_boot(get_absolute_time());
        FRESULT fr = create_image();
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
    for (int s = 0; s < SLOTS; s++) {
        if (slot_blk[s] >= 0) used++;
        if (slot_blk[s] >= 0 && slot_gen[s] != slot_saved[s]) dirty++;
    }
    sh_head(zrmd ? "ZRMD-1" : "ZRD-1V", "%02Xh-%02Xh, emulated", base, base + 3);
    sh_line("image", "%s%s", sh_path(path_), away ? ", the SD card is on the PC" : "");
    if (dirty) sh_line("cache", "%d of %d blocks, %d changed (not on the SD card yet)", used, SLOTS, dirty);
    else sh_line("cache", "%d of %d blocks, nothing to write", used, SLOTS);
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
        if (s >= 0) memcpy(buf + done, data[s] + o, k);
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
            memcpy(data[s] + o, buf + done, k);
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

// the image open in it (as given when mounted), NULL = none; the web marks it "in use" (firmware/web_api.c)
const char *ramdisk_image(void) {
    return open_ ? path_ : NULL;
}
