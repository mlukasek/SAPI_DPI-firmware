// System time of the DPI, see systime.h.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "pico/stdlib.h"
#include "pico/aon_timer.h"
#include "hardware/sync.h"
#include "config.h"
#include "systime.h"
#include "shell.h"

#define SECTION "time"
#define DEFAULT_TZ "CET-1CEST,M3.5.0,M10.5.0/3"
#define CHECK_US 100000u                // core 0 compares its published time with the AON timer this often
#define TOLERANCE_US 20000              // a bigger difference: someone has set the AON timer (Unicard SETTIME)
#define REANCHOR_US (10u * 60u * 1000000u)      // the microsecond timer of core 1 must not wrap (71 min)
#define T1980 315532800u                // 1.1.1980 00:00:00 since 1970

static bool inited;
static char tz[48] = DEFAULT_TZ;

// published for core 1: the local time was pub_sec + 0 us when time_us_32() was pub_us (sequence: odd = writing)
static volatile uint32_t pub_seq, pub_sec, pub_us;
static int32_t pub_off;                 // local - UTC used for it (summer time changes it)

static systime_source_t source;
static uint32_t set_ms;                 // when the clock was set last (ms since start)
static uint32_t last_check;

// ---- calendar (from SAPIemu src/chips/rtc72421.cpp) ----

int32_t __not_in_flash_func(systime_days_from_civil)(int y, int m, int d) {
    y -= m <= 2;
    const int32_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153u * (unsigned)(m + (m > 2 ? -3 : 9)) + 2) / 5 + (unsigned)d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int32_t)doe - 719468;
}

void __not_in_flash_func(systime_civil_from_days)(int32_t z, int *y, int *m, int *d) {
    z += 719468;
    const int32_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int32_t yy = (int32_t)yoe + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yy + (*m <= 2));
}

// local - UTC in seconds at that UTC time (the time zone of newlib: TZ)
static int32_t tz_offset(uint32_t utc) {
    time_t t = (time_t)utc;
    struct tm lt;
    localtime_r(&t, &lt);
    int64_t local = (int64_t)systime_days_from_civil(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday) * 86400 +
                    lt.tm_hour * 3600 + lt.tm_min * 60 + lt.tm_sec;
    return (int32_t)(local - (int64_t)utc);
}

// ---- the time for core 1 ----

static void publish(uint32_t sec, uint32_t at_us, int32_t off) {
    uint32_t q = pub_seq;
    pub_seq = q + 1;
    __dmb();
    pub_sec = sec;
    pub_us = at_us;
    __dmb();
    pub_seq = q + 2;
    pub_off = off;
}

// the published local time at the moment 'at' of time_us_32()
static void __not_in_flash_func(local_at)(uint32_t at, uint32_t *sec, uint32_t *us) {
    uint32_t q, s, p;
    do {
        q = pub_seq;
        __dmb();
        s = pub_sec;
        p = pub_us;
        __dmb();
    } while ((q & 1) || q != pub_seq);
    uint32_t el = at - p;
    uint32_t n = el / 1000000u;
    *sec = s + n;
    *us = el - n * 1000000u;
}

void __not_in_flash_func(systime_local)(uint32_t *sec, uint32_t *us) {
    local_at(time_us_32(), sec, us);
}

// ---- the AON timer (UTC) ----

static bool aon_now(uint32_t *utc, uint32_t *us, uint32_t *at) {
    struct timespec ts;
    *at = time_us_32();
    if (!aon_timer_is_running() || !aon_timer_get_time(&ts)) return false;
    *utc = (uint32_t)ts.tv_sec;
    *us = (uint32_t)(ts.tv_nsec / 1000) + 500;  // the timer counts whole milliseconds: the middle of one
    if (*us >= 1000000u) {
        *us -= 1000000u;
        (*utc)++;
    }
    return true;
}

void systime_set_utc(uint32_t sec, uint32_t us, systime_source_t src) {
    struct timespec ts = {.tv_sec = (time_t)sec, .tv_nsec = (long)us * 1000};
    if (aon_timer_is_running()) aon_timer_set_time(&ts);
    else aon_timer_start(&ts);
    int32_t off = tz_offset(sec);
    publish(sec + (uint32_t)off, time_us_32() - us, off);
    source = src;
    set_ms = to_ms_since_boot(get_absolute_time());
}

void systime_set_local(uint32_t sec, uint32_t us, systime_source_t src) {
    int32_t off = tz_offset(sec - (uint32_t)pub_off);
    uint32_t utc = sec - (uint32_t)off;
    int32_t off2 = tz_offset(utc);      // the guess was on the other side of a summer time change
    if (off2 != off) utc = sec - (uint32_t)off2;
    systime_set_utc(utc, us, src);
}

void systime_init(void) {
    if (inited) return;
    inited = true;
    char v[48];
    if (config_get(SECTION, "tz", v, sizeof(v)) && v[0]) snprintf(tz, sizeof(tz), "%s", v);
    setenv("TZ", tz, 1);
    tzset();
    uint32_t utc, us, at;
    if (aon_now(&utc, &us, &at)) {      // started by the Repository API (1.1.1980 UTC) or still running after reset
        int32_t off = tz_offset(utc);
        publish(utc + (uint32_t)off, at - us, off);
    } else {
        systime_set_local(T1980, 0, SYSTIME_NONE);
    }
    last_check = time_us_32();
}

void systime_poll(void) {
    if (!inited) return;
    uint32_t now = time_us_32();
    if (now - last_check < CHECK_US) return;
    last_check = now;
    uint32_t utc, us, at, ps, pus;
    if (!aon_now(&utc, &us, &at)) return;
    local_at(at, &ps, &pus);
    uint32_t pub_utc = ps - (uint32_t)pub_off;
    int64_t diff = ((int64_t)utc - pub_utc) * 1000000 + (int64_t)us - pus;
    int32_t off = tz_offset(utc);       // localtime_r: some tens of microseconds, 10 times a second
    if (diff > TOLERANCE_US || diff < -TOLERANCE_US) {
        // the AON timer was set past us: the Unicard SETTIME (common/repo)
        publish(utc + (uint32_t)off, at - us, off);
        source = SYSTIME_SAPI;
        set_ms = to_ms_since_boot(get_absolute_time());
    } else if (off != pub_off) {
        publish(utc + (uint32_t)off, at - us, off);     // summer time began or ended
    } else if (now - pub_us > REANCHOR_US) {
        uint32_t n = (now - pub_us) / 1000000u;
        publish(pub_sec + n, pub_us + n * 1000000u, pub_off);   // the same time, a newer moment
    }
}

systime_source_t systime_source(void) {
    return source;
}

const char *systime_source_name(systime_source_t src) {
    static const char *const names[] = {"not set", "NTP", "console", "SAPI"};
    return src <= SYSTIME_SAPI ? names[src] : "?";
}

void systime_print(void) {
    uint32_t sec, us;
    systime_local(&sec, &us);
    int y, m, d;
    systime_civil_from_days((int32_t)(sec / 86400), &y, &m, &d);
    uint32_t s = sec % 86400;
    int32_t off = pub_off;
    sh_head("time", "%04d-%02d-%02d %02lu:%02lu:%02lu.%03lu", y, m, d, (unsigned long)(s / 3600),
            (unsigned long)(s / 60 % 60), (unsigned long)(s % 60), (unsigned long)(us / 1000));
    sh_line("zone", "UTC%c%ld:%02ld (TZ %s)", off < 0 ? '-' : '+', (long)(labs(off) / 3600), (long)(labs(off) / 60 % 60),
            tz);
    if (source == SYSTIME_NONE) {
        sh_line("set by", "%snobody yet%s: counting from 1.1.1980 (NTP, 'time set', Unicard SETTIME or the RTC card)",
                sh_red(), sh_off());
    } else {
        sh_line("set by", "%s, %lu s ago", systime_source_name(source),
                (unsigned long)((to_ms_since_boot(get_absolute_time()) - set_ms) / 1000));
    }
}
