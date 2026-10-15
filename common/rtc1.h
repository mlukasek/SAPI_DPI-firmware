// RTC-1 real time clock board of the SAPI-1 (Tesla Liberec, 6XV 122 84), from SAPIemu src/cards/rtc1.cpp and
// docs/desky/RTC-1.md. 16 ports from the base (A0h in the programs of J. Biba):
//   +0..+3    8255 DD2: PA, PB, PC = the 20-bit real time counter (bits 0-7, 8-15, 16-18 on PC0-2, 19 on PC3)
//   +4..+7    8253 DD5 (user): its clocks and gates go only to the XC2 connector, here registers only
//   +8..+11   8253 DD6 (system): CLK2 = Phi2 of the bus, OUT2 = CLK0 = CLK1, gates high
//   +12..+15  write: load the real time counter from the 8255 output pins (with PC6 = 1)
// The counter counts 2 s periods. It follows the system time of the DPI (NTP), as the periods since Monday
// midnight, so the weekly clock RTCZ.COM shows the day and time at once; a program that loads it sets an offset.
// Watchdog: /RTL is low while PC7 and OUT0 of DD6 are high; /RES clears the 8255 (PC7) and that releases it.
// The /INT output (only on XC2) is not emulated: the software polls.
//   [card.rtc1]
//   type=RTC-1
//   base=A0h          ; multiple of 16 (switches SA1-SA8, jumper A7)
//   phi2_khz=2000     ; Phi2 of the bus that clocks DD6
//   watchdog=1        ; 0 = never pull /RTL

#pragma once

#include <stdbool.h>

bool rtc1_init(void);
void rtc1_poll(void);                   // core 0: the watchdog
void rtc1_reset(void);                  // SAPI reset: the 8255 (the 8253s have no reset, the counter has a battery)
void rtc1_print(void);
