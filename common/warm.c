// The state of the emulated cards over a restart of the DPI, see warm.h. Core 0.

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "ff.h"
#include "config.h"
#include "warm.h"

#define MAGIC 0x4D524157u               // "WARM"
#define BLOB 768                       // 2026-10-26: 512 -> 768 and 12 -> 16 records (the mutes of benchcheck.c)
#define KEEPS 16
#define WARM_FILE "0:/DPI/WARM.BIN"

typedef struct {
    char tag[24];
    uint16_t len;
} rec_t;                                // followed by len bytes

static struct {
    uint32_t magic, version, used, crc;
    uint8_t blob[BLOB];
} copy;
static uint8_t __uninitialized_ram(kept)[sizeof(copy)] __attribute__((aligned(4)));   // the copy as the last snapshot left it

static struct {
    char tag[24];
    size_t len;
    void (*save)(void *buf);
    void (*restore)(const void *buf);
} keeps[KEEPS];
static int n_keeps;
static uint32_t next_ms;


static uint32_t crc32(const uint8_t *p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

static bool valid(void) {
    return copy.magic == MAGIC && copy.version == WARM_VERSION && copy.used <= BLOB &&
           crc32(copy.blob, copy.used) == copy.crc;
}

void warm_keep(const char *tag, size_t len, void (*save)(void *buf), void (*restore)(const void *buf)) {
    if (n_keeps >= KEEPS) {
        config_problem("warm state full: '%s' is not kept over a restart of the DPI", tag);
        return;
    }
    snprintf(keeps[n_keeps].tag, sizeof(keeps[0].tag), "%s", tag);
    keeps[n_keeps].len = len;
    keeps[n_keeps].save = save;
    keeps[n_keeps].restore = restore;
    n_keeps++;
}

void warm_restore(void) {
    memcpy(&copy, kept, sizeof(copy));
    const char *from = "RAM";
    static FIL f;
    if (f_open(&f, WARM_FILE, FA_READ) == FR_OK) {           // 'dpi keep' before new firmware over USB
        if (!valid()) {
            UINT br = 0;
            f_read(&f, &copy, sizeof(copy), &br);
            from = "/DPI/WARM.BIN";
        }
        f_close(&f);
        f_unlink(WARM_FILE);                                 // used once at most
    }
    if (!valid()) return;               // after a power cut, or another layout: the cards start from reset
    static char names[256];
    names[0] = 0;
    int n = 0;
    for (size_t at = 0; at + sizeof(rec_t) <= copy.used;) {
        rec_t r;
        memcpy(&r, copy.blob + at, sizeof(r));
        at += sizeof(r);
        if (at + r.len > copy.used) break;
        for (int i = 0; i < n_keeps; i++) {
            if (!strncmp(keeps[i].tag, r.tag, sizeof(r.tag)) && keeps[i].len == r.len) {
                keeps[i].restore(copy.blob + at);
                size_t l = strlen(names);
                snprintf(names + l, sizeof(names) - l, "%s%s", n++ ? ", " : "", r.tag);
            }
        }
        at += r.len;
    }
    if (n) config_log("restart: the cards keep their state, from %s (%s)", from, names);
}

static void snapshot(void) {
    size_t at = 0;
    for (int i = 0; i < n_keeps; i++) {
        if (at + sizeof(rec_t) + keeps[i].len > BLOB) break;
        rec_t r;
        memset(&r, 0, sizeof(r));
        memcpy(r.tag, keeps[i].tag, sizeof(r.tag));
        r.len = (uint16_t)keeps[i].len;
        memcpy(copy.blob + at, &r, sizeof(r));
        at += sizeof(r);
        keeps[i].save(copy.blob + at);
        at += keeps[i].len;
    }
    copy.magic = MAGIC;
    copy.version = WARM_VERSION;
    copy.used = (uint32_t)at;
    copy.crc = crc32(copy.blob, at);
    ((volatile uint32_t *)kept)[0] = 0;                 // a restart in the middle: no copy rather than half a one
    memcpy(kept + 4, (const uint8_t *)&copy + 4, sizeof(copy) - 4);
    ((volatile uint32_t *)kept)[0] = MAGIC;
}

void warm_poll(void) {
    if (!n_keeps) return;
    uint32_t ms = to_ms_since_boot(get_absolute_time());
    if ((int32_t)(ms - next_ms) < 0) return;
    next_ms = ms + 100;
    snapshot();
}

void warm_save_now(void) {
    if (n_keeps) snapshot();
}

bool warm_save_file(void) {
    if (!n_keeps) return false;
    snapshot();
    static FIL f;
    if (f_open(&f, WARM_FILE, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
    UINT bw = 0;
    FRESULT fr = f_write(&f, &copy, sizeof(copy), &bw);
    return f_close(&f) == FR_OK && fr == FR_OK && bw == sizeof(copy);
}
