// Real time clock Epson RTC-72421 of the ZRMD-1 card (step 21), 16 ports from 70h, 4-bit registers (the upper
// 4 bits read 1). From SAPIemu src/chips/rtc72421.cpp and docs/desky/ZRMD-1.md.
//   0 S1, 1 S10, 2 MI1, 3 MI10, 4 H1, 5 H10 (b2 PM in the 12 h mode), 6 D1, 7 D10, 8 MO1, 9 MO10, A Y1, B Y10,
//   C W (weekday, 0 = Sunday), D CD (b0 HOLD, b1 BUSY, b2 IRQ FLAG, b3 30s ADJ), E CE (b0 MASK, b1 ITRPT/STND,
//   b3-2 period 1/64 s, 1 s, 1 min, 1 h), F CF (b0 RESET, b1 STOP, b2 24/12, b3 TEST)
// The clock is the system time of the DPI (common/systime: NTP, time zone) plus an offset that changes when a
// program sets the time. While the system time is not set (no NTP), setting the card sets the system time.
// HOLD keeps the registers of that moment (the clock goes on), STOP stops the time; the IRQ flag is set every
// period and can be polled in CD (the interrupt output itself is not emulated: the DPI runs in BM mode).
//   [card.rtc]
//   type=RTC-72421     ; or ZRMD-1
//   base=70h           ; multiple of 16 (ZRMD-1: 70h, RTC421.COM of J. Biba expects it there)

#pragma once

#include <stdbool.h>

bool rtc72421_init(void);
void rtc72421_poll(void);               // core 0: the time set by the Z80 goes to the system time if that is not set
void rtc72421_print(void);
void rtc72421_follow_system(void);    // the card shows the system time again (console 'time rtc')
