// NTP client (step 21): the lwIP SNTP app asks the server from DPI.INI [time] ntp (default pool.ntp.org, off = none) when
// Wi-Fi is connected, and then every hour; the answer sets the system time (common/systime). The step's
// lwipopts.h sends the answer here: SNTP_SET_SYSTEM_TIME_US(sec, us) -> ntp_set_time().

#pragma once

#include <stdint.h>

void ntp_poll(void);                    // core 0 main loop: starts SNTP once Wi-Fi is up, applies an answer
void ntp_sync(void);                    // ask now (console 'time sync')
void ntp_print(void);
void ntp_set_time(uint32_t sec, uint32_t us);   // lwIP (core 0, network context): UTC from the server
