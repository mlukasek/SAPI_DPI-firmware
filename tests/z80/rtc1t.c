/* RTC-1 test (2026-10-25): the 20-bit counter of two-second steps (8255 PA, PB, PC0-PC3 at A0h-A2h), read twice
 * until both reads agree, as RTCZ does it. The emulated card counts from Monday 0:00 by the time of the DPI.
 *   RTC1T      the counter, the day and the time it means
 * Build: zcc +cpm -O2 -o rtc1t.com rtc1t.c (z88dk-nightly)
 */
#include <stdio.h>

#define P 0xA0

static unsigned long rd(void)
{
    unsigned long a, b;
    do {
        a = inp(P) | ((unsigned int)inp(P + 1) << 8) | ((unsigned long)(inp(P + 2) & 0x0F) << 16);
        b = inp(P) | ((unsigned int)inp(P + 1) << 8) | ((unsigned long)(inp(P + 2) & 0x0F) << 16);
    } while (a != b);
    return a;
}

int main(void)
{
    static const char *const day[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
    unsigned long c = rd(), s = c * 2;
    unsigned int d = (unsigned int)(s / 86400UL);
    s %= 86400UL;
    printf("RTC1T: counter %lu = %s %02u:%02u:%02u\n", c, d < 7 ? day[d] : "??", (unsigned int)(s / 3600),
           (unsigned int)(s / 60 % 60), (unsigned int)(s % 60));
    return 0;
}
