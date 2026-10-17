// Real time clock RTC-72421 (ZRMD-1), see rtc72421.h. The registers live on core 1 (the Z80 reads and writes them
// through devio); core 0 only prints them and moves a time set by the Z80 into the system time.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "devio.h"
#include "dpi_lock.h"
#include "warm.h"
#include "config.h"
#include "systime.h"
#include "rtc72421.h"
#include "shell.h"

#define SECTION "card.rtc"

static dpi_lock_t lock;
static bool on;
static uint8_t base = 0x70;

// the chip (core 1, under the lock)
static uint32_t offset;                 // card time - system time in seconds (modulo 2^32)
static uint32_t offset_at;              // time_us_32() of its last change
static uint8_t reg[13];                 // the digits as the Z80 sees them
static bool hold, stop, mode24 = true, dirty;   // dirty: written digits not yet turned into the offset
static uint8_t cd, ce, cf = 0x04;       // 24 h, running: RTC421.COM then shows the time without asking for INIT
static uint8_t w_adj;                   // weekday register - weekday of the date: the chip counts W on its own
static uint32_t irq_mark;               // the period in which the IRQ flag was cleared

// over a restart of the DPI (warm.h): set with RTC421.COM, the card keeps its own time and mode
typedef struct {
    uint32_t offset;
    uint8_t cd, ce, cf, w_adj;
    bool hold, stop, mode24;
} kept_t;

static void keep_save(void *buf) {
    kept_t *k = buf;
    dpi_lock(&lock);
    k->offset = offset;
    k->cd = cd;
    k->ce = ce;
    k->cf = cf;
    k->w_adj = w_adj;
    k->hold = hold;
    k->stop = stop;
    k->mode24 = mode24;
    dpi_unlock(&lock);
}

static void keep_restore(const void *buf) {
    const kept_t *k = buf;
    offset = k->offset;
    cd = k->cd;
    ce = k->ce;
    cf = k->cf;
    w_adj = k->w_adj;
    hold = k->hold;
    stop = k->stop;
    mode24 = k->mode24;
}

static void __not_in_flash_func(card_now)(uint32_t *sec, uint32_t *us) {
    systime_local(sec, us);
    *sec += offset;
}

static void __not_in_flash_func(load_fields)(void) {
    uint32_t t, us;
    card_now(&t, &us);
    int32_t days = (int32_t)(t / 86400);
    uint32_t s = t % 86400;
    int y, mo, d;
    systime_civil_from_days(days, &y, &mo, &d);
    int h = (int)(s / 3600), mi = (int)(s / 60 % 60), sc = (int)(s % 60), yy = y % 100;
    reg[0] = (uint8_t)(sc % 10);
    reg[1] = (uint8_t)(sc / 10);
    reg[2] = (uint8_t)(mi % 10);
    reg[3] = (uint8_t)(mi / 10);
    if (mode24) {
        reg[4] = (uint8_t)(h % 10);
        reg[5] = (uint8_t)(h / 10);
    } else {
        int h12 = h % 12 == 0 ? 12 : h % 12;
        reg[4] = (uint8_t)(h12 % 10);
        reg[5] = (uint8_t)((h12 / 10) | (h >= 12 ? 4 : 0));
    }
    reg[6] = (uint8_t)(d % 10);
    reg[7] = (uint8_t)(d / 10);
    reg[8] = (uint8_t)(mo % 10);
    reg[9] = (uint8_t)(mo / 10);
    reg[10] = (uint8_t)(yy % 10);
    reg[11] = (uint8_t)(yy / 10);
    reg[12] = (uint8_t)((days + 4 + w_adj) % 7);        // 1.1.1970 was a Thursday (4)
}

// the digits -> the offset (a program has set the time)
static void __not_in_flash_func(store_fields)(void) {
    int s = reg[0] + reg[1] * 10, mi = reg[2] + reg[3] * 10, h;
    if (mode24) {
        h = reg[4] + (reg[5] & 3) * 10;
    } else {
        int h12 = reg[4] + (reg[5] & 1) * 10;
        h = h12 % 12 + ((reg[5] & 4) ? 12 : 0);
    }
    int d = reg[6] + reg[7] * 10, mo = reg[8] + reg[9] * 10, yy = reg[10] + reg[11] * 10;
    if (mo < 1) mo = 1;
    if (mo > 12) mo = 12;
    if (d < 1) d = 1;
    int32_t days = systime_days_from_civil(yy < 70 ? 2000 + yy : 1900 + yy, mo, d);
    uint32_t t = (uint32_t)days * 86400u + (uint32_t)(h * 3600 + mi * 60 + s);
    uint32_t sys, us;
    systime_local(&sys, &us);
    offset = t - sys;
    offset_at = time_us_32();
    w_adj = (uint8_t)(((reg[12] & 7) % 7 + 7 - (uint32_t)(days + 4) % 7) % 7);
}

// the number of the current IRQ period (1/64 s, 1 s, 1 min, 1 h): the flag is up when it differs from irq_mark
static uint32_t __not_in_flash_func(period)(void) {
    uint32_t t, us;
    card_now(&t, &us);
    switch ((ce >> 2) & 3) {
    case 0: return t * 64u + us / 15625u;
    case 1: return t;
    case 2: return t / 60u;
    default: return t / 3600u;
    }
}

static uint8_t __not_in_flash_func(rtc_read)(uint8_t port) {
    int r = (port - base) & 15;
    uint8_t v;
    dpi_lock(&lock);
    if (r < 13) {
        if (!hold && !stop && !dirty) load_fields();
        v = reg[r];
    } else if (r == 13) {
        v = cd & 0x01;                  // BUSY never: the registers are not updated in steps
        if (period() != irq_mark) v |= 0x04;
    } else if (r == 14) {
        v = ce;
    } else {
        v = cf;
    }
    dpi_unlock(&lock);
    return (uint8_t)(v | 0xF0);         // D4-D7 are not driven by the chip
}

static void __not_in_flash_func(rtc_write)(uint8_t port, uint8_t v) {
    int r = (port - base) & 15;
    v &= 0x0F;
    dpi_lock(&lock);
    if (r < 13) {
        if (!dirty && !hold && !stop) load_fields();
        reg[r] = v;
        dirty = true;
        if (!hold && !stop) {
            store_fields();
            dirty = false;
        }
    } else if (r == 13) {
        bool h = v & 1;
        if (!(v & 4)) irq_mark = period();      // writing 0 clears the IRQ flag
        if (v & 8) {                            // 30 s adjust: to the nearest minute (the bit clears itself)
            uint32_t t, us;
            card_now(&t, &us);
            uint32_t s = t % 60;
            offset += s >= 30 ? 60 - s : (uint32_t)-(int32_t)s;
            offset_at = time_us_32();
        }
        cd = v & 0x01;
        if (!hold && h && !stop && !dirty) load_fields();      // HOLD: the registers of this moment
        if (hold && !h && dirty && !stop) {
            store_fields();
            dirty = false;
        }
        hold = h;
    } else if (r == 14) {
        ce = v;
        irq_mark = period();
    } else {
        bool st = (v & 2) != 0;
        mode24 = (v & 4) != 0;
        if (v & 1) {                            // RESET: the seconds start again from 0 (as SAPIemu)
            uint32_t t, us;
            card_now(&t, &us);
            offset -= t % 60;
            offset_at = time_us_32();
        }
        if (!stop && st && !hold && !dirty) load_fields();      // STOP: the time stands
        if (stop && !st) {                                      // and goes on from there
            dirty = true;
            if (!hold) {
                store_fields();
                dirty = false;
            }
        }
        stop = st;
        cf = v;
    }
    dpi_unlock(&lock);
}

bool rtc72421_init(void) {
    char v[32];
    uint32_t n;
    if (!config_get(SECTION, "type", v, sizeof(v))) return false;
    if (strcasecmp(v, "RTC-72421") && strcasecmp(v, "72421") && strcasecmp(v, "ZRMD-1") &&
        strcasecmp(v, "ZRMD-1-RTC")) {
        config_problem("DPI.INI [" SECTION "] type=%s: RTC-72421 or ZRMD-1, card off", v);
        return false;
    }
    if (config_get(SECTION, "base", v, sizeof(v))) {
        if (config_num(v, 0xF0, &n) && (n & 15) == 0) base = (uint8_t)n;
        else config_problem("DPI.INI [" SECTION "] base=%s: a multiple of 16, 70h kept", v);
    }
    systime_init();
    irq_mark = period();
    static char tag[24];
    snprintf(tag, sizeof(tag), "RTC 72421 %02Xh", base);
    warm_keep(tag, sizeof(kept_t), keep_save, keep_restore);
    on = true;
    devio_map(base, (uint8_t)(base + 15), rtc_read, rtc_write, DEVIO_WRITE_WAIT);
    config_log("RTC 72421 on %02Xh-%02Xh", base, base + 15);
    return true;
}

void rtc72421_poll(void) {
    // the Z80 set the card while the DPI had no time (no NTP): that is the time now, for the files and Unicard too.
    // Only once the setting is over (RTC421.COM: RESET clears the seconds first, then STOP, HOLD, the digits...).
    if (!on || systime_source() != SYSTIME_NONE || !offset || hold || stop || dirty ||
        time_us_32() - offset_at < 2000000u) {
        return;
    }
    dpi_lock(&lock);
    uint32_t sys, us;
    systime_local(&sys, &us);
    uint32_t d = offset;
    offset = 0;
    systime_set_local(sys + d, us, SYSTIME_SAPI);       // a few hundred microseconds under the lock: once
    dpi_unlock(&lock);
}

void rtc72421_follow_system(void) {
    dpi_lock(&lock);
    offset = 0;
    w_adj = 0;
    dirty = false;
    dpi_unlock(&lock);
}

void rtc72421_print(void) {
    if (!on) return;
    static const char *const wd[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    uint8_t r[13], c[3];
    bool h, s, m24;
    int32_t off;
    dpi_lock(&lock);
    if (!hold && !stop && !dirty) load_fields();
    memcpy(r, reg, sizeof(r));
    c[0] = cd;
    c[1] = ce;
    c[2] = cf;
    h = hold;
    s = stop;
    m24 = mode24;
    off = (int32_t)offset;
    dpi_unlock(&lock);
    sh_head("RTC 72421", "%02Xh-%02Xh", base, base + 15);
    char diff[40];
    if (off) snprintf(diff, sizeof(diff), "%+ld s against the system time", (long)off);
    else snprintf(diff, sizeof(diff), "as the system time");
    sh_line("time", "%d%d.%d%d.%d%d %d%d:%d%d:%d%d%s %s, %s", r[7], r[6], r[9], r[8], r[11], r[10],
            m24 ? r[5] : r[5] & 1, r[4], r[3], r[2], r[1], r[0], m24 ? "" : (r[5] & 4 ? " PM" : " AM"), wd[r[12] % 7],
            diff);
    if (sh_detail()) {
        sh_line("registers", "CD %X CE %X CF %X: HOLD %d, STOP %d, %s, IRQ period %s, W=%d", c[0], c[1], c[2], h, s,
                m24 ? "24 h" : "12 h", (const char *const[]){"1/64 s", "1 s", "1 min", "1 h"}[(c[1] >> 2) & 3], r[12]);
    }
}
