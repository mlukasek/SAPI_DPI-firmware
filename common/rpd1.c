// RPD-1 floppy disk controller, see rpd1.h. From SAPIemu src/cards/rpd1.cpp, with these changes for the Pico:
// - time in half microseconds of the Pico timer (64-bit) instead of CPU cycles; the position on the track comes
//   from the low 32 bits of the byte number, so core 1 never needs a 64-bit division (the disk jumps once in
//   38 hours);
// - no track buffer of 5208 bytes: the byte at a position is computed from the IBM 3740 layout; only the 3328 data
//   bytes of the track under the head and the CRCs of its data fields are in RAM, per drive;
// - core 0 reads a track from the SD card when the head comes to it (a step takes 8 ms, the head 35 ms, so it is
//   there in time) and writes changed tracks back 0.5 s after the last write. A read of data the track buffer does
//   not have yet holds the Z80 in WAIT until core 0 has it (the disk turns on meanwhile, the software tries again).

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "hardware/timer.h"
#include "ff.h"
#include "ini.h"
#include "devio.h"
#include "dpi_lock.h"
#include "config.h"
#include "rpd1.h"
#include "sdhealth.h"
#include "shell.h"
#include "warm.h"
#include "pool.h"

#define SECTION "card.rpd"
#define TRACKS 77
#define LAST_TRACK 82                   // the mechanical stop (as SAPIemu)
#define SECTORS 26
#define SECSIZE 128
#define TRACK_BYTES (SECTORS * SECSIZE)
#define IMAGE_SIZE (TRACKS * TRACK_BYTES)        // 256256
#define TRACK_LEN 5208                  // bytes per revolution
#define FIRST_SECTOR 73                 // gap 40, 6 zeros, FC, gap 26
#define SECTOR_LEN 188                  // 6 zeros, ID 7, gap 11, 6 zeros, FB, 128 B, CRC 2, gap 27
#define ID_MARK 6
#define DATA_MARK 30
#define BYTE_T 64                       // a byte: 32 us in half microseconds
#define WRITE_DELAY_US 500000u
#define DRIVES 2
#define WRITTEN_MAX 256                 // a sector write: zeros, mark, 128 B, CRC, FF and a little more

enum { M_ID, M_DATA };
static const uint8_t C_RE = 0x01, C_WE = 0x02, C_RDM = 0x04, C_RAM = 0x08;

typedef struct {
    // core 0
    FIL fil;
    bool open;
    char path[80];
    uint32_t saved;                     // gen on the SD card
    // shared
    volatile bool present;              // a disk in the drive (image open, SD card not lent)
    bool wp;
    volatile int16_t track;             // head position (core 1)
    volatile int16_t loaded;            // track in data[] (-1 none), set by core 0
    volatile bool ready;                // data[] may be used (core 0 clears it while it reloads)
    volatile uint32_t gen;              // incremented by every sector write (core 1)
    volatile uint32_t wtime;            // time_us_32() of the last write
    uint8_t data[TRACK_BYTES];
    uint16_t dcrc[SECTORS];             // CRC of every data field (FB + 128 B)
} drive_t;

static drive_t *drv;                    // DRIVES of them (8.4 KB), from the RAM pool while the card is on (pool.h)
static dpi_lock_t lock;
static bool on;
static char folder[48] = "/PMD32";
static uint64_t step_t = 8 * 2000u, settle_t = 35 * 2000u;     // half microseconds
static volatile bool away;

// controller (core 1, under the lock)
typedef struct {
    uint8_t rl, lsb;
    bool msb_next;
    uint16_t value;
} counter_t;
static int sel;
static uint8_t drive_ctrl, ctrl;
static bool head_loaded, wf;
static uint64_t head_ready_at, head_unload_at, step_ready_at;   // half microseconds
static counter_t cnt[3];
static uint16_t n1, n2;
static bool cnt0_armed, cnt1_armed, ovfl, tout_dam;
static uint64_t cnt0_expire, cnt1_fire;
static uint32_t transfers;
static bool streaming;
static uint64_t stream_b, consumed_b;   // byte numbers: the mark found, the last byte the CPU read
static int sync_sector = -1;
static bool writing, holding_full, shift_started;
static uint8_t holding;
static uint64_t shifted_b;
static uint8_t written[WRITTEN_MAX];
static int nwritten, write_sector = -1, write_drive, write_track;

// statistics
static volatile uint32_t st_ids, st_reads, st_writes, st_overruns, st_late, st_waits, st_wait_max;
static uint32_t st_loads, st_writebacks;

// ---- time and the disk ----

static inline uint64_t __not_in_flash_func(now_us64)(void) {
    uint32_t hi = timer_hw->timerawh, lo;
    for (;;) {
        lo = timer_hw->timerawl;
        uint32_t hi2 = timer_hw->timerawh;
        if (hi2 == hi) break;
        hi = hi2;
    }
    return (uint64_t)hi << 32 | lo;
}

static inline uint64_t __not_in_flash_func(now_t)(void) {       // half microseconds
    return now_us64() << 1;
}

static inline uint64_t __not_in_flash_func(byte_now)(void) {    // number of the byte under the head (32 us each)
    return now_us64() >> 5;
}

static inline int __not_in_flash_func(pos_of)(uint64_t b) {     // its position on the track (32-bit division)
    return (int)((uint32_t)b % TRACK_LEN);
}

static inline bool __not_in_flash_func(reached)(uint64_t now, uint64_t at) {
    return now >= at;
}

static uint16_t __not_in_flash_func(crc_update)(uint16_t crc, uint8_t b) {      // CRC-CCITT, IBM 3740
    crc ^= (uint16_t)(b << 8);
    for (int i = 0; i < 8; i++) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    return crc;
}

static uint16_t __not_in_flash_func(data_crc)(const uint8_t *p) {
    uint16_t crc = crc_update(0xFFFF, 0xFB);
    for (int i = 0; i < SECSIZE; i++) crc = crc_update(crc, p[i]);
    return crc;
}

static uint8_t __not_in_flash_func(reverse8)(uint8_t v) {
    v = (uint8_t)((v & 0xF0) >> 4 | (v & 0x0F) << 4);
    v = (uint8_t)((v & 0xCC) >> 2 | (v & 0x33) << 2);
    return (uint8_t)((v & 0xAA) >> 1 | (v & 0x55) << 1);
}

// The track data of drive d may be used: wait for core 0 if it does not have them yet (the Z80 waits in WAIT).
// Called and returns with the lock held; false = no disk.
static bool __not_in_flash_func(track_ready)(drive_t *d) {
    uint32_t t0 = 0;
    bool waited = false;                // not t0 | 1: ahead of the clock, the difference wrapped (plan 12.3)
    while (d->present && !(d->ready && d->loaded == d->track)) {
        if (!waited) {
            waited = true;
            t0 = time_us_32();
            st_waits++;
        }
        dpi_unlock(&lock);
        tight_loop_contents();
        dpi_lock(&lock);
    }
    if (waited) {
        uint32_t w = time_us_32() - t0;
        if (w > st_wait_max) st_wait_max = w;
    }
    return d->present;
}

// The byte at position pos (0..TRACK_LEN-1) of the track under the head of drive d.
static uint8_t __not_in_flash_func(byte_at)(drive_t *d, int pos) {
    if (!d->present || d->track >= TRACKS) return 0xFF;    // no disk, or beyond the formatted tracks: no marks
    if (pos < 40) return 0xFF;
    if (pos < 46) return 0x00;
    if (pos == 46) return 0xFC;                             // index address mark (not used by the software)
    if (pos < FIRST_SECTOR) return 0xFF;
    int k = (pos - FIRST_SECTOR) / SECTOR_LEN, o = (pos - FIRST_SECTOR) % SECTOR_LEN;
    if (k >= SECTORS || o < 6) return k >= SECTORS ? 0xFF : 0x00;
    if (o < 13) {
        uint8_t id[5] = {0xFE, (uint8_t)d->track, 0, (uint8_t)(k + 1), 0};
        if (o < 11) return id[o - 6];
        uint16_t crc = 0xFFFF;
        for (int i = 0; i < 5; i++) crc = crc_update(crc, id[i]);
        return o == 11 ? (uint8_t)(crc >> 8) : (uint8_t)crc;
    }
    if (o < 24) return 0xFF;
    if (o < 30) return 0x00;
    if (o == 30) return 0xFB;
    if (o >= 161) return 0xFF;
    if (!track_ready(d)) return 0xFF;
    if (o < 159) return d->data[k * SECSIZE + o - 31];
    return o == 159 ? (uint8_t)(d->dcrc[k] >> 8) : (uint8_t)d->dcrc[k];
}

// The first mark of a kind at byte number b0 or later: its byte number and sector. false: no disk.
static bool __not_in_flash_func(next_mark)(drive_t *d, uint64_t b0, int kind, uint64_t *b, int *sector) {
    if (!d->present || d->track >= TRACKS) return false;
    int pos = pos_of(b0);
    int first = FIRST_SECTOR + (kind == M_ID ? ID_MARK : DATA_MARK);
    int k = pos <= first ? 0 : (pos - first + SECTOR_LEN - 1) / SECTOR_LEN;
    uint64_t base = b0 - (uint64_t)pos;
    if (k >= SECTORS) {
        k = 0;
        base += TRACK_LEN;
    }
    *b = base + (uint64_t)(first + k * SECTOR_LEN);
    *sector = k;
    return true;
}

// ---- the controller (core 1) ----

static bool __not_in_flash_func(tout)(void) {
    uint64_t now = now_t();
    if ((ctrl & (C_RE | C_WE)) && cnt0_armed && reached(now, cnt0_expire)) return true;
    return tout_dam && cnt1_armed && reached(now, cnt1_fire);
}

// The written stream (zeros, data mark, 128 bytes, CRC, FF) replaces the data field of the sector whose ID was
// found last.
static void __not_in_flash_func(write_commit)(void) {
    int i = 0;
    while (i < nwritten && written[i] == 0x00) i++;
    if (i >= nwritten) return;
    uint8_t m = written[i];
    drive_t *d = &drv[write_drive];
    if ((m != 0xFB && m != 0xF8) || nwritten < i + 1 + SECSIZE || write_sector < 0 || write_track >= TRACKS ||
        d->wp || d->track != write_track || !track_ready(d)) {
        nwritten = 0;
        return;
    }
    volatile uint8_t *dst = &d->data[write_sector * SECSIZE];  // volatile: GCC would call memcpy (in flash)
    for (int k = 0; k < SECSIZE; k++) dst[k] = written[i + 1 + k];
    d->dcrc[write_sector] = data_crc(d->data + write_sector * SECSIZE);    // the image keeps no data marks: FB
    d->gen++;
    d->wtime = time_us_32();
    st_writes++;
    nwritten = 0;
}

// Shift the holding register to the disk at every byte boundary once the write gate (counter 1 after the ID mark)
// is open; an empty register there is data late (WF).
static void __not_in_flash_func(write_update)(void) {
    if (!writing || !cnt1_armed) return;
    uint64_t latest = byte_now();
    uint64_t first = (cnt1_fire + BYTE_T - 1) / BYTE_T;     // the first byte boundary after the gate opened
    if (shifted_b + 1 > first) first = shifted_b + 1;
    for (uint64_t b = first; b <= latest; b++) {
        if (holding_full) {
            if (nwritten < WRITTEN_MAX) written[nwritten++] = holding;
            holding_full = false;
            shift_started = true;
        } else if (shift_started) {
            if (!wf) st_late++;
            wf = true;                  // data late
            break;
        }
        if (nwritten >= WRITTEN_MAX) break;
    }
    if (latest > shifted_b) shifted_b = latest;
}

static void __not_in_flash_func(transfer)(void) {
    transfers++;
    if (transfers < (uint32_t)(n2 ? n2 : 65536) + 1u) return;
    ovfl = true;                        // OVFL clears the control bits D3-D0, the table pointer stays
    write_update();
    if (writing) {
        write_commit();
        writing = false;
    }
    ctrl &= 0xE0;
    streaming = false;
    tout_dam = false;
}

static void __not_in_flash_func(control)(uint8_t v) {
    uint8_t old = ctrl;
    drive_t *d = &drv[sel];
    write_update();
    if ((old & C_WE) && !(v & C_WE) && writing) {
        write_commit();
        writing = false;
    }
    ctrl = v;
    if (!(v & C_RE)) {
        streaming = false;
        tout_dam = false;
    }
    if ((v & C_RE) && !(old & C_RE) && !(v & (C_RAM | C_RDM))) {     // plain read of the stream
        streaming = true;
        stream_b = byte_now() + 1;
        consumed_b = stream_b - 1;
    }
    if ((v & C_RE) && (v & (C_RAM | C_RDM))) {
        uint64_t b;
        int s;
        int kind = (v & C_RAM) ? M_ID : M_DATA;
        streaming = false;
        tout_dam = false;
        if (next_mark(d, byte_now() + 1, kind, &b, &s)) {
            uint64_t t = b * BYTE_T;                            // the time of the mark
            if (kind == M_ID) {                                 // SYC starts counter 1 (mode 5, 0.5 us clock)
                sync_sector = s;
                cnt1_fire = t + (uint64_t)(n1 ? n1 : 65536) + 1u;
                cnt1_armed = true;
                st_ids++;
            } else if (cnt1_armed && cnt1_fire < t) {           // the data mark comes too late
                tout_dam = true;
                return;
            } else {
                st_reads++;
            }
            streaming = true;
            stream_b = b;
            consumed_b = b - 1;
        }
    }
    if ((v & C_WE) && !(old & C_WE)) {
        writing = true;
        holding_full = false;
        shift_started = false;
        nwritten = 0;
        shifted_b = byte_now();
        write_sector = sync_sector;
        write_drive = sel;
        write_track = d->track;
        if (d->wp || !d->present) wf = true;   // the drive refuses to write
    }
}

static void __not_in_flash_func(counter_loaded)(int n) {
    uint16_t v = cnt[n].value;
    if (n == 0) {
        cnt0_armed = true;
        cnt0_expire = now_t() + ((uint64_t)(v ? v : 65536) + 1u) * BYTE_T;
    } else if (n == 1) {
        n1 = v;
        cnt1_armed = false;
        tout_dam = false;
    } else {
        n2 = v;
        transfers = 0;
        ovfl = false;
    }
}

static uint8_t __not_in_flash_func(rpd_read)(uint8_t port) {
    uint8_t data = 0xFF;
    dpi_lock(&lock);
    drive_t *d = &drv[sel];
    if (port == 0x24) {
        if (!writing) {
            if (streaming) {
                uint64_t latest = byte_now();
                if (latest >= stream_b) {
                    if (latest > consumed_b + 1 && consumed_b + 1 >= stream_b) st_overruns++;
                    data = byte_at(d, pos_of(latest));
                    consumed_b = latest;
                }
            }
            if (ctrl & C_RE) transfer();
        }
    } else if (port == 0x25) {
        int drn = 1;
        if (writing) {
            write_update();
            drn = holding_full ? 1 : 0;
        } else if (streaming) {
            uint64_t latest = byte_now();
            drn = (latest >= stream_b && latest > consumed_b) ? 0 : 1;
        }
        data = (uint8_t)((ctrl & 0xE0) | (ovfl ? 0x10 : 0) | (tout() ? 0x08 : 0) | (drn << 2));
    } else if (port == 0x3C) {
        uint64_t now = now_t();
        bool rdy = d->present;
        data = 0;
        if (head_loaded && reached(now, head_ready_at) && !reached(now, head_unload_at)) data |= 0x80;     // HLR
        if (reached(now, step_ready_at)) data |= 0x40;                                                       // STR
        if (d->track == 0) data |= 0x20;                                                                     // T00
        if (rdy && pos_of(byte_now()) < 16) data |= 0x10;                                                    // INDX
        if (rdy && d->wp) data |= 0x08;                                                                      // WP
        if (rdy) data |= 0x04;                                                                               // RDY
        if (wf) data |= 0x02;                                                                                // WF
    }
    dpi_unlock(&lock);
    return data;                        // 20h-23h: the driver never reads the counters back (FFh)
}

static void __not_in_flash_func(rpd_write)(uint8_t port, uint8_t data) {
    dpi_lock(&lock);
    drive_t *d = &drv[sel];
    uint64_t now = now_t();
    if (port == 0x23) {
        uint8_t cw = reverse8(data);
        int sc = cw >> 6;
        if (sc != 3) {
            cnt[sc].rl = (cw >> 4) & 3;
            cnt[sc].msb_next = false;
        }
    } else if (port <= 0x22) {
        counter_t *c = &cnt[port - 0x20];
        uint8_t v = reverse8(data);
        bool loaded = true;
        if (c->rl == 1) {
            c->value = v;
        } else if (c->rl == 2) {
            c->value = (uint16_t)(v << 8);
        } else if (!c->msb_next) {
            c->lsb = v;
            c->msb_next = true;
            loaded = false;
        } else {
            c->value = (uint16_t)(c->lsb | v << 8);
            c->msb_next = false;
        }
        if (loaded) counter_loaded(port - 0x20);
    } else if (port == 0x24) {
        if (writing) {
            write_update();
            holding = data;
            holding_full = true;
            transfer();
        }
    } else if (port == 0x25) {
        control(data);
    } else if (port == 0x3C) {
        int s = data & 1;
        if (s != sel) {
            sel = s;
            head_loaded = false;
        }
        if (data & 0x02) wf = false;    // FR
        drive_ctrl = data;
    } else if (port == 0x3D) {          // head load; unloads after 8 revolutions without another 3Dh
        if (!head_loaded || reached(now, head_unload_at)) {
            head_loaded = true;
            head_ready_at = now + settle_t;
        }
        head_unload_at = now + 8ull * TRACK_LEN * BYTE_T;
    } else if (port == 0x3E) {          // one step, DIR = 3Ch D2 (1 = inwards); core 0 brings the new track
        if (drive_ctrl & 0x04) {
            if (d->track < LAST_TRACK) d->track++;
        } else if (d->track > 0) {
            d->track--;
        }
        step_ready_at = now + step_t;
    }
    dpi_unlock(&lock);                  // 3Fh: test interrupt (not used by the software)
}

// over a restart of the DPI (warm.h): the BIOS knows on which track it left each head
typedef struct {
    int16_t track[DRIVES];
    int8_t sel;
    uint8_t drive_ctrl, ctrl;
    counter_t cnt[3];
} kept_t;

static void keep_save(void *buf) {
    kept_t *k = buf;
    dpi_lock(&lock);
    for (int i = 0; i < DRIVES; i++) k->track[i] = drv[i].track;
    k->sel = (int8_t)sel;
    k->drive_ctrl = drive_ctrl;
    k->ctrl = ctrl;
    memcpy(k->cnt, cnt, sizeof(cnt));
    dpi_unlock(&lock);
}

static void keep_restore(const void *buf) {
    const kept_t *k = buf;
    for (int i = 0; i < DRIVES; i++) {
        if (k->track[i] >= 0 && k->track[i] < TRACKS) drv[i].track = k->track[i];
    }
    sel = k->sel >= 0 && k->sel < DRIVES ? k->sel : 0;
    drive_ctrl = k->drive_ctrl;
    ctrl = k->ctrl;
    memcpy(cnt, k->cnt, sizeof(cnt));
}

void rpd1_reset(void) {
    if (!on) return;
    dpi_lock(&lock);
    ctrl = drive_ctrl = 0;
    sel = 0;
    head_loaded = wf = false;
    memset(cnt, 0, sizeof(cnt));
    for (int i = 0; i < 3; i++) cnt[i].rl = 3;
    cnt0_armed = cnt1_armed = ovfl = tout_dam = false;
    streaming = writing = false;
    transfers = 0;
    dpi_unlock(&lock);
}

// ---- core 0: images, tracks ----

// The track goes to the card from a copy: core 1 may write into data[] meanwhile, and a byte changed between the
// CRC the SD driver takes and its DMA made the card refuse the block (seen with the RAM disk 2026-10-20, ramdisk.c).
static uint8_t *bounce;

static void write_back(drive_t *d) {
    uint32_t g = d->gen;
    const uint8_t *src = d->data;
    if (bounce) {
        memcpy(bounce, src, TRACK_BYTES);
        src = bounce;
    }
    UINT n = 0;
    FRESULT fr = f_lseek(&d->fil, (FSIZE_t)d->loaded * TRACK_BYTES);
    if (fr == FR_OK) fr = f_write(&d->fil, src, TRACK_BYTES, &n);
    if (fr == FR_OK) fr = f_sync(&d->fil);
    if (fr != FR_OK) sd_health_error("RPD-1 write", fr);
    if (fr == FR_OK && n == TRACK_BYTES) {
        d->saved = g;
        st_writebacks++;
    } else {
        printf("\n[rpd] %s: track %d not written (FatFs %d)\n", d->path, d->loaded, fr);
        d->saved = g;                   // do not try again forever
    }
}

static void load_track(drive_t *d, int t) {
    dpi_lock(&lock);
    d->ready = false;                   // core 1 waits from now on
    dpi_unlock(&lock);
    if (d->loaded >= 0 && d->gen != d->saved) write_back(d);
    UINT n = 0;
    if (f_lseek(&d->fil, (FSIZE_t)t * TRACK_BYTES) != FR_OK || f_read(&d->fil, d->data, TRACK_BYTES, &n) != FR_OK) {
        n = 0;
        sd_health_error("RPD-1 read", (FRESULT)d->fil.err);
    }
    if (n < TRACK_BYTES) memset(d->data + n, 0xE5, TRACK_BYTES - n);
    for (int s = 0; s < SECTORS; s++) d->dcrc[s] = data_crc(d->data + s * SECSIZE);
    st_loads++;
    dpi_lock(&lock);
    d->loaded = (int16_t)t;
    d->ready = true;
    dpi_unlock(&lock);
}

void rpd1_poll(void) {
    if (!on || away) return;
    for (int i = 0; i < DRIVES; i++) {
        drive_t *d = &drv[i];
        if (!d->present) continue;
        int want = d->track;
        uint32_t w = d->wtime;          // before the clock: core 1 may write a newer one meanwhile (plan 12.3)
        uint32_t us = time_us_32();
        if (d->loaded >= 0 && d->gen != d->saved && (want != d->loaded || us - w >= WRITE_DELAY_US)) {
            write_back(d);
        }
        if (want != d->loaded && want < TRACKS) load_track(d, want);
    }
}

static void close_drive(drive_t *d) {
    if (!d->open) return;
    dpi_lock(&lock);
    d->present = false;
    dpi_unlock(&lock);
    if (d->loaded >= 0 && d->gen != d->saved) write_back(d);
    f_close(&d->fil);
    d->open = false;
    d->loaded = -1;
}

static const char *full_path(const char *name, char *buf, size_t size) {
    if (name[0] == '/') snprintf(buf, size, "0:%s", name);
    else snprintf(buf, size, "0:%s/%s", folder, name);
    return buf;
}

// a 256256-byte image into drive i; "" = empty. Returns an error text or NULL.
static const char *mount(int i, const char *name, bool wp) {
    drive_t *d = &drv[i];
    close_drive(d);
    d->path[0] = 0;
    if (!name[0]) return NULL;
    char p[80];
    full_path(name, p, sizeof(p));
    if (f_open(&d->fil, p, wp ? FA_READ : (FA_READ | FA_WRITE)) != FR_OK) return "cannot open";
    sd_health_track(&d->fil);
    if (f_size(&d->fil) != IMAGE_SIZE) {
        f_close(&d->fil);
        return "not an 8\" SS SD image (256256 bytes)";
    }
    d->open = true;
    snprintf(d->path, sizeof(d->path), "%s", p);
    d->saved = d->gen;
    d->loaded = -1;
    dpi_lock(&lock);
    d->wp = wp;
    d->ready = false;
    d->present = true;
    dpi_unlock(&lock);
    return NULL;
}

bool rpd1_init(void) {
    char v[80];
    uint32_t n;
    if (!config_get(SECTION, "type", v, sizeof(v))) return false;
    if (strcasecmp(v, "RPD-1")) {
        config_problem("DPI.INI [" SECTION "] type=%s: RPD-1, card off", v);
        return false;
    }
    drv = pool_take("RPD-1", sizeof(drive_t) * DRIVES);
    if (!drv) {
        config_problem("RPD-1: no %u B in the RAM pool ('mem'), card off", (unsigned)(sizeof(drive_t) * DRIVES));
        return false;
    }
    bounce = pool_take("RPD-1", TRACK_BYTES);  // NULL: tracks straight from data[]
    if (config_get(SECTION, "folder", v, sizeof(v)) && v[0]) snprintf(folder, sizeof(folder), "%s", v);
    if (config_get(SECTION, "step_ms", v, sizeof(v)) && config_num(v, 50, &n) && n) step_t = (uint64_t)n * 2000u;
    if (config_get(SECTION, "settle_ms", v, sizeof(v)) && config_num(v, 500, &n)) settle_t = (uint64_t)n * 2000u;
    for (int i = 0; i < DRIVES; i++) {
        drv[i].loaded = -1;
        char k[8], w[8];
        snprintf(k, sizeof(k), "drive_%c", 'a' + i);
        if (!config_get(SECTION, k, v, sizeof(v)) || !v[0]) continue;
        snprintf(k, sizeof(k), "wp_%c", 'a' + i);
        bool wp = config_get(SECTION, k, w, sizeof(w)) && w[0] == '1';
        const char *e = mount(i, v, wp);
        if (e) config_log("RPD-1 drive %c: %s: %s", 'A' + i, v, e);
    }
    warm_keep("RPD-1 20h", sizeof(kept_t), keep_save, keep_restore);
    on = true;
    rpd1_reset();
    devio_map(0x20, 0x25, rpd_read, rpd_write, DEVIO_WRITE_WAIT);
    devio_map(0x3C, 0x3C, rpd_read, rpd_write, DEVIO_WRITE_WAIT);
    devio_map(0x3D, 0x3F, NULL, rpd_write, DEVIO_WRITE_WAIT);           // write only, as the real board
    config_log("RPD-1 on 20h-25h and 3Ch-3Fh, drives %s, %s", drv[0].open ? drv[0].path : "empty",
               drv[1].open ? drv[1].path : "empty");
    return true;
}

void rpd1_print(void) {
    if (!on) return;
    sh_head("RPD-1", "20h-25h, 3Ch-3Fh");
    for (int i = 0; i < DRIVES; i++) {
        drive_t *d = &drv[i];
        char label[12];
        snprintf(label, sizeof(label), "drive %c", 'A' + i);
        sh_line(label, "%s%s%s%s", d->open ? sh_path(d->path) : "empty", d->wp ? ", write protected" : "",
                d->gen != d->saved ? ", changes not on the SD card yet" : "", i == sel ? " (selected)" : "");
    }
    if (sh_detail()) {
        sh_line("heads", "A on track %d (loaded %d), B on track %d (loaded %d)", drv[0].track, drv[0].loaded,
                drv[1].track, drv[1].loaded);
        sh_line("sectors", "%lu ID marks, %lu read, %lu written; %lu bytes skipped (Z80 late), %lu writes late",
                (unsigned long)st_ids, (unsigned long)st_reads, (unsigned long)st_writes, (unsigned long)st_overruns,
                (unsigned long)st_late);
        sh_line("tracks", "%lu loaded, %lu written back; the Z80 waited %lu times (at most %lu us)",
                (unsigned long)st_loads, (unsigned long)st_writebacks, (unsigned long)st_waits,
                (unsigned long)st_wait_max);
    }
}

static void save_drive(int i) {
    char k[8];
    snprintf(k, sizeof(k), "drive_%c", 'a' + i);
    const char *p = drv[i].path;
    char rel[80];
    snprintf(rel, sizeof(rel), "%s", p[0] ? p + 2 : "");            // without "0:"
    size_t fl = strlen(folder);
    const char *name = rel;
    if (!strncasecmp(rel, folder, fl) && rel[fl] == '/') name = rel + fl + 1;
    FRESULT fr = ini_set(CONFIG_PATH, SECTION, k, name);
    snprintf(k, sizeof(k), "wp_%c", 'a' + i);
    if (fr == FR_OK) fr = ini_set(CONFIG_PATH, SECTION, k, drv[i].wp && p[0] ? "1" : "");
    config_log("RPD-1 drive %c: %s%s%s", 'A' + i, name[0] ? name : "ejected", drv[i].wp && p[0] ? " (wp)" : "",
               fr == FR_OK ? "" : ", DPI.INI not written");
}

void rpd1_command(char *args) {
    if (!on) {
        printf("RPD-1 is off (DPI.INI [card.rpd] type=RPD-1)\n");
        return;
    }
    char *rest = NULL;
    char *cmd = args ? strtok_r(args, " ", &rest) : NULL;
    if (cmd && !strcmp(cmd, "flush")) {
        for (int i = 0; i < DRIVES; i++) {
            if (drv[i].loaded >= 0 && drv[i].gen != drv[i].saved) write_back(&drv[i]);
        }
    } else if (cmd) {
        char *dv = strtok_r(NULL, " ", &rest);
        int i = dv ? (dv[0] | 0x20) - 'a' : -1;
        if (i < 0 || i >= DRIVES || dv[1] || (strcmp(cmd, "eject") && strcmp(cmd, "mount")) ||
            (!strcmp(cmd, "mount") && !(rest && *rest))) {
            printf("usage: disk mount rpd <A|B> <image> [wp], disk eject rpd <A|B>, disk flush\n");
            return;
        }
        bool wp = false;
        const char *name = "";
        if (!strcmp(cmd, "mount")) {
            size_t n = strlen(rest);
            if (n > 3 && !strcmp(rest + n - 3, " wp")) {
                wp = true;
                rest[n - 3] = 0;
            }
            name = rest;
        }
        const char *e = mount(i, name, wp);
        if (e) printf("%c: %s: %s\n", 'A' + i, name, e);
        else save_drive(i);
    }
    rpd1_print();
}

void rpd1_sd_leaving(void) {
    if (!on) return;
    for (int i = 0; i < DRIVES; i++) {
        if (drv[i].open) {
            close_drive(&drv[i]);
            drv[i].open = true;         // to be opened again when the card comes back (path kept)
        }
    }
    away = true;
}

void rpd1_sd_back(void) {
    if (!on || !away) return;
    away = false;
    for (int i = 0; i < DRIVES; i++) {
        if (!drv[i].open) continue;
        drv[i].open = false;
        char name[80];
        snprintf(name, sizeof(name), "%s", drv[i].path + 2);      // the full path without "0:"
        const char *e = mount(i, name, drv[i].wp);
        if (e) printf("\n[rpd] drive %c: %s: %s\n", 'A' + i, name, e);
    }
}

// the image open in it (as given when mounted), NULL = none; the web marks it "in use" (firmware/web_api.c)
const char *rpd1_image(int drive) {
    return drv && drive >= 0 && drive < DRIVES && drv[drive].open ? drv[drive].path : NULL;
}
