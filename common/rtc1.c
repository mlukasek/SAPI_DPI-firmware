// RTC-1, see rtc1.h. The registers live on core 1 (devio handlers, under the lock); core 0 watches the watchdog.
// The system 8253 is not clocked tick by tick: its counts are computed from the time since they were loaded
// (Phi2 cycles for counter 2, OUT2 periods for counters 0 and 1). Modes 0, 2 and 3 count, the gate triggered
// modes 1 and 5 never start (gates are high, no edge), mode 4 counts as 0.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/timer.h"
#include "devio.h"
#include "dpi_bus.h"
#include "dpi_lock.h"
#include "warm.h"
#include "i8255.h"
#include "config.h"
#include "systime.h"
#include "rtc1.h"
#include "shell.h"

#define SECTION "card.rtc1"
#define MASK 0xFFFFFu                   // 20 bits
#define WEEK 604800u
#define MONDAY 259200u                  // 1.1.1970 was a Thursday: + 3 days = the week starts on Monday

typedef struct {
    uint8_t mode, rl;
    bool bcd, loaded, wr_msb, rd_msb, latched;
    uint8_t lsb;
    uint16_t latch;
    uint32_t n;                         // loaded count as a number (0 = 65536, BCD 10000)
    uint64_t t_load;                    // microseconds (64-bit) when it was loaded
} ctr_t;

static dpi_lock_t lock;
static bool on, watchdog = true;
static uint8_t base = 0xA0;
static uint64_t phi2_q16 = 2u << 16;    // Phi2 cycles per microsecond, 16.16
static i8255_t ppi;
static ctr_t user[3], sys[3];
static uint32_t offset;                 // counter = periods of the system time since Monday + offset (20 bits)
static bool rtl_low;
static uint32_t rtl_since, rtl_count;

static inline uint64_t __not_in_flash_func(now_us)(void) {
    uint32_t hi = timer_hw->timerawh, lo;
    for (;;) {
        lo = timer_hw->timerawl;
        uint32_t hi2 = timer_hw->timerawh;
        if (hi2 == hi) break;
        hi = hi2;
    }
    return (uint64_t)hi << 32 | lo;
}

// ---- the real time counter ----

static uint32_t __not_in_flash_func(periods)(void) {   // 2 s periods since Monday 00:00 of the system time
    uint32_t sec, us;
    systime_local(&sec, &us);
    return ((sec + MONDAY) % WEEK) / 2;
}

static uint32_t __not_in_flash_func(value)(void) {
    return (periods() + offset) & MASK;
}

// ---- 8253 ----

static uint32_t __not_in_flash_func(from_bcd)(uint16_t v) {
    return (v & 15) + ((v >> 4) & 15) * 10 + ((v >> 8) & 15) * 100 + ((v >> 12) & 15) * 1000;
}

static uint16_t __not_in_flash_func(to_bcd)(uint32_t v) {
    return (uint16_t)(v % 10 | (v / 10 % 10) << 4 | (v / 100 % 10) << 8 | (v / 1000 % 10) << 12);
}

// x / n for n <= 65536 with 32-bit divisions (a Cortex-M33 instruction each, not a library call in flash): 16 bits
// at a time, the remainder stays below n
static uint64_t __not_in_flash_func(div64_16)(uint64_t x, uint32_t n) {
    uint64_t q = 0;
    uint32_t rem = 0;
    for (int s = 48; s >= 0; s -= 16) {
        uint32_t cur = rem << 16 | (uint32_t)((x >> s) & 0xFFFFu);
        uint32_t d = cur / n;
        rem = cur - d * n;
        q = q << 16 | d;
    }
    return q;
}

// input clocks of a system counter since it was loaded: Phi2 for counter 2, OUT2 rising edges for 0 and 1
static uint64_t __not_in_flash_func(clocks)(int i, uint64_t t) {
    uint64_t phi = ((t - sys[i].t_load) * phi2_q16) >> 16;
    if (i == 2) return phi;
    const ctr_t *c2 = &sys[2];
    if (!c2->loaded || (c2->mode & 3) < 2 || c2->n < 2) return 0;     // OUT2 does not oscillate
    // Phi2 cycles since counter 2 was loaded, now and when counter i was loaded, in 64 bits: cut to 32 bits each
    // (until 2026-10-28) they wrapped at different times after 35.8 min at 2 MHz, the difference went negative and
    // a watchdog of counter 0 reset SAPI (plan 12.3)
    uint64_t at = ((t - c2->t_load) * phi2_q16) >> 16;
    uint64_t before = sys[i].t_load > c2->t_load ? ((sys[i].t_load - c2->t_load) * phi2_q16) >> 16 : 0;
    return div64_16(at, c2->n) - div64_16(before, c2->n);
}

static uint32_t __not_in_flash_func(count_now)(const ctr_t *c, uint64_t k) {   // the count after k input clocks
    if (!c->loaded) return 0;
    uint32_t n = c->n, kk = (uint32_t)k;
    switch (c->mode & 7) {
    case 0:
    case 4: return (n - kk % n + n) % n;                                    // down from n, wraps
    case 2:
    case 6: return n - kk % n;                                              // n .. 1
    case 3:
    case 7: return n < 2 ? n : n - 2 * (kk % (n / 2));                      // by 2, twice per period
    default: return n;                                                      // 1, 5: waits for a gate edge
    }
}

static uint16_t __not_in_flash_func(count_reg)(const ctr_t *c, uint32_t v) {
    if (c->bcd) return to_bcd(v % 10000);
    return (uint16_t)v;
}

static uint8_t __not_in_flash_func(ctr_read)(ctr_t *set, int i, bool clocked) {
    ctr_t *c = &set[i];
    uint16_t v;
    if (c->latched) {
        v = c->latch;
    } else {
        v = count_reg(c, count_now(c, clocked ? clocks(i, now_us()) : 0));
    }
    uint8_t b;
    if (c->rl == 1) b = (uint8_t)v;
    else if (c->rl == 2) b = (uint8_t)(v >> 8);
    else {
        b = c->rd_msb ? (uint8_t)(v >> 8) : (uint8_t)v;
        if (c->rd_msb) c->latched = false;
        c->rd_msb = !c->rd_msb;
        return b;
    }
    c->latched = false;
    return b;
}

static void __not_in_flash_func(ctr_write)(ctr_t *set, int reg, uint8_t v, bool clocked) {
    if (reg == 3) {                     // control word
        int sc = v >> 6;
        if (sc == 3) return;            // read-back command: not on the 8253
        ctr_t *c = &set[sc];
        int rl = (v >> 4) & 3;
        if (rl == 0) {                  // counter latch
            if (!c->latched) {
                c->latch = count_reg(c, count_now(c, clocked ? clocks(sc, now_us()) : 0));
                c->latched = true;
                c->rd_msb = false;
            }
            return;
        }
        c->rl = (uint8_t)rl;
        c->mode = (v >> 1) & 7;
        c->bcd = v & 1;
        c->loaded = false;
        c->wr_msb = c->rd_msb = c->latched = false;
        return;
    }
    ctr_t *c = &set[reg];
    uint16_t raw;
    if (c->rl == 1) raw = v;
    else if (c->rl == 2) raw = (uint16_t)(v << 8);
    else if (!c->wr_msb) {
        c->lsb = v;
        c->wr_msb = true;
        return;
    } else {
        raw = (uint16_t)(c->lsb | v << 8);
        c->wr_msb = false;
    }
    uint32_t n = c->bcd ? from_bcd(raw) : raw;
    c->n = n ? n : (c->bcd ? 10000 : 65536);
    c->t_load = now_us();
    c->loaded = true;
}

// ---- the board (core 1) ----

static bool __not_in_flash_func(pc_out)(int bit) {      // an 8255 port C pin driven high as an output
    uint8_t c = ppi.ctrl;
    bool output = bit >= 4 ? !(c & 0x08) : !(c & 0x01);
    return output && (ppi.out_c & (1u << bit));
}

static void __not_in_flash_func(set_pins)(void) {        // the counter through 100k on the 8255 pins
    uint32_t v = value();
    ppi.pins_a = (uint8_t)v;
    ppi.pins_b = (uint8_t)(v >> 8);
    uint8_t c = (uint8_t)((v >> 16) & 0x07);
    if (v & 0x80000) c |= 0x08;         // jumper 9-11: bit 19 on PC3
    c |= 0x30;                          // PC4 (/STB A, open with the factory jumpers), PC5 (XC2/30): open
    ppi.pins_c = c;                     // PC6, PC7: pull-downs
}

static uint8_t __not_in_flash_func(rtc1_read)(uint8_t port) {
    int r = port & 0x0F;
    uint8_t v = 0xFF;
    dpi_lock(&lock);
    if (r < 3) {
        set_pins();
        bool strobed_a = (ppi.ctrl & 0x40) || ((ppi.ctrl & 0x60) == 0x20 && (ppi.ctrl & 0x10));
        if (r == 0 && strobed_a) i8255_strobe_a(&ppi, ppi.pins_a);   // /STB A open: the latch follows (RTCZ: B3h)
        v = i8255_read(&ppi, r);
    } else if (r >= 4 && r < 7) {
        v = ctr_read(user, r - 4, false);
    } else if (r >= 8 && r < 11) {
        v = ctr_read(sys, r - 8, true);
    }
    dpi_unlock(&lock);
    return v;                           // control words and +12..15: nothing drives the internal bus
}

static void __not_in_flash_func(rtc1_write)(uint8_t port, uint8_t d) {
    int r = port & 0x0F;
    dpi_lock(&lock);
    if (r < 4) {
        i8255_write(&ppi, r, d);
    } else if (r < 8) {
        ctr_write(user, r - 4, d, false);
    } else if (r < 12) {
        ctr_write(sys, r - 8, d, true);
    } else if (pc_out(6)) {             // load strobe: the J inputs of the 4029s see the 8255 pins
        uint8_t c = ppi.ctrl;
        uint32_t v = value();
        bool mode0_a = !(c & 0x60), mode0_b = !(c & 0x04);
        if (mode0_a && !(c & 0x10)) v = (v & ~0xFFu) | ppi.out_a;
        if (mode0_b && !(c & 0x02)) v = (v & ~0xFF00u) | ((uint32_t)ppi.out_b << 8);
        if (mode0_b && !(c & 0x01)) v = (v & ~0x70000u) | ((uint32_t)(ppi.out_c & 0x07) << 16);
        if (mode0_a && !(c & 0x01)) v = (v & ~0x80000u) | ((uint32_t)((ppi.out_c >> 3) & 1) << 19);
        offset = (v - periods()) & MASK;
    }
    dpi_unlock(&lock);
}

// ---- core 0 ----

// OUT0 of the system 8253 is high now (mode 0: after its count, the other modes: most of the time)
static bool out0_high(void) {
    const ctr_t *c = &sys[0];
    if (!c->loaded) return false;
    uint32_t m = c->mode & 7;
    if (m == 0 || m == 4) return m == 0 && clocks(0, now_us()) >= c->n;
    if (m == 2 || m == 6) return true;  // low for one clock per period only
    if (m == 3 || m == 7) return count_now(c, clocks(0, now_us())) > c->n / 2 || c->n < 2;
    return true;                        // 1, 5: high until triggered
}

void rtc1_poll(void) {
    if (!on || !watchdog) return;
    dpi_lock(&lock);
    bool fire = pc_out(7) && out0_high();
    dpi_unlock(&lock);
    uint32_t now = time_us_32();
    if (fire && !rtl_low && dpi_bus_sapi_running()) {
        dpi_bus_rtl(true);
        rtl_low = true;
        rtl_since = now;
        rtl_count++;
        printf("\n[rtc1] watchdog: OUT0 and PC7 high, /RTL low (SAPI reset)\n");
    } else if (rtl_low && (!fire || now - rtl_since > 300000u)) {
        dpi_bus_rtl(false);                         // /RES cleared PC7 (or 300 ms passed)
        rtl_low = false;
    }
}

void rtc1_reset(void) {
    if (!on) return;
    dpi_lock(&lock);
    i8255_reset(&ppi);                  // PC6, PC7 low: no load, no watchdog
    dpi_unlock(&lock);
}

// over a restart of the DPI (warm.h)
static void keep_save(void *buf) {
    dpi_lock(&lock);
    i8255_save(&ppi, buf);
    dpi_unlock(&lock);
}

static void keep_restore(const void *buf) {
    i8255_restore(&ppi, buf);
}

bool rtc1_init(void) {
    char v[32];
    uint32_t n;
    if (!config_get(SECTION, "type", v, sizeof(v))) return false;
    if (strcasecmp(v, "RTC-1")) {
        config_problem("DPI.INI [" SECTION "] type=%s: RTC-1, card off", v);
        return false;
    }
    if (config_get(SECTION, "base", v, sizeof(v))) {
        if (config_num(v, 0xF0, &n) && (n & 15) == 0) base = (uint8_t)n;
        else config_problem("DPI.INI [" SECTION "] base=%s: a multiple of 16, A0h kept", v);
    }
    if (config_get(SECTION, "phi2_khz", v, sizeof(v)) && config_num(v, 10000, &n) && n) {
        phi2_q16 = ((uint64_t)n << 16) / 1000u;
    }
    if (config_get(SECTION, "watchdog", v, sizeof(v))) watchdog = v[0] == '1';
    systime_init();
    i8255_init(&ppi);
    for (int i = 0; i < 3; i++) user[i].rl = sys[i].rl = 3;
    static char tag[24];
    snprintf(tag, sizeof(tag), "RTC-1 %02Xh 8255", base);
    warm_keep(tag, sizeof(i8255_kept_t), keep_save, keep_restore);
    on = true;
    devio_map(base, (uint8_t)(base + 15), rtc1_read, rtc1_write, DEVIO_WRITE_WAIT);
    config_log("RTC-1 on %02Xh-%02Xh%s", base, base + 15, watchdog ? "" : ", watchdog off");
    return true;
}

void rtc1_print(void) {
    if (!on) return;
    static const char *const day[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    dpi_lock(&lock);
    uint32_t c = value();
    uint8_t ctrl = ppi.ctrl;
    bool pc7 = pc_out(7);
    uint32_t n[3];
    uint8_t mode[3];
    for (int i = 0; i < 3; i++) {
        n[i] = sys[i].loaded ? sys[i].n : 0;
        mode[i] = sys[i].mode;
    }
    dpi_unlock(&lock);
    uint32_t s = (c % (WEEK / 2)) * 2;
    sh_head("RTC-1", "%02Xh-%02Xh", base, base + 15);
    sh_line("time", "%s %02lu:%02lu:%02lu (a week from Monday)", day[s / 86400 % 7], (unsigned long)(s / 3600 % 24),
            (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
    sh_line("watchdog", "%s, /RTL pulled %lu times", watchdog ? "on" : "off", (unsigned long)rtl_count);
    if (sh_detail()) {
        sh_line("counter", "%05lXh, 8255 CW %02X, PC7 %d", (unsigned long)c, ctrl, pc7);
        sh_line("8253", "counter 0 mode %u n %lu, 1 mode %u n %lu, 2 mode %u n %lu", mode[0], (unsigned long)n[0],
                mode[1], (unsigned long)n[1], mode[2], (unsigned long)n[2]);
    }
}
