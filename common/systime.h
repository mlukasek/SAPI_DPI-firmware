// System time of the DPI (step 21): the AON timer of the RP2350 (from the crystal) keeps UTC; the time zone from
// DPI.INI turns it into local time. Everything that needs the time uses this clock: the RTC card (common/rtc72421),
// the Unicard GETTIME/SETTIME (common/repo, which sets the AON timer itself), FatFs file times (get_fattime).
// The time comes from NTP (common/ntp), the console ('time set'), the Z80 (Unicard SETTIME, or the RTC card while
// no other source has set the clock). Without any of them the clock starts at 1.1.1980 00:00 as the Unicard.
//   [time]
//   ntp=pool.ntp.org                   ; NTP server, off = no NTP
//   tz=CET-1CEST,M3.5.0,M10.5.0/3      ; POSIX time zone (Czech time with summer time)
//
// Core 1 cannot call the AON timer or localtime (flash, newlib locks): core 0 publishes the local time at a moment
// of the microsecond timer, and core 1 adds the microseconds since then (systime_local).

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    SYSTIME_NONE = 0,           // not set: counting from 1.1.1980
    SYSTIME_NTP,
    SYSTIME_CONSOLE,
    SYSTIME_SAPI,               // set by a program on SAPI (Unicard SETTIME, RTC card)
} systime_source_t;

void systime_init(void);                // [time] from DPI.INI, the clock running; more calls do nothing
void systime_poll(void);                // core 0 main loop: notices clock changes, summer time, publishes for core 1

// local time now, seconds since 1.1.1970 and microseconds within the second; core 1 safe (from RAM)
void systime_local(uint32_t *sec, uint32_t *us);

// set the clock: UTC (NTP), or the local time (console, SAPI); seconds since 1970 and microseconds
void systime_set_utc(uint32_t sec, uint32_t us, systime_source_t src);
void systime_set_local(uint32_t sec, uint32_t us, systime_source_t src);

systime_source_t systime_source(void);
const char *systime_source_name(systime_source_t src);
void systime_print(void);

// local - UTC in seconds at that UTC time ([time] tz of DPI.INI, summer time too); core 0 (newlib localtime_r)
int32_t systime_utc_offset(uint32_t utc);

// calendar helpers (proleptic Gregorian, days since 1.1.1970), from RAM for core 1
int32_t systime_days_from_civil(int y, int m, int d);
void systime_civil_from_days(int32_t days, int *y, int *m, int *d);
