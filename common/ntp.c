// NTP client, see ntp.h.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "hardware/sync.h"
#include "lwip/apps/sntp.h"
#include "config.h"
#include "wifi.h"
#include "systime.h"
#include "ntp.h"
#include "shell.h"

static char server[64] = "pool.ntp.org";
static bool configured, off, started;
static uint32_t answers, last_ms;

// the answer, from the network context: applied by ntp_poll (with the microseconds that passed since)
static volatile bool got;
static volatile uint32_t got_sec, got_us, got_at;

void ntp_set_time(uint32_t sec, uint32_t us) {
    got_sec = sec;
    got_us = us;
    got_at = time_us_32();
    got = true;
}

void ntp_poll(void) {
    if (!configured) {
        configured = true;
        char v[64];
        if (config_get("time", "ntp", v, sizeof(v))) snprintf(server, sizeof(server), "%s", v);
        off = !server[0] || !strcasecmp(server, "off");     // SETCONFIG cannot write an empty value
    }
    if (off) return;
    static uint8_t last_wifi;
    uint8_t w = wifi_state();
    if (!started && w == WIFI_CONNECTED) {
        cyw43_arch_lwip_begin();
        sntp_setoperatingmode(SNTP_OPMODE_POLL);
        sntp_setservername(0, server);  // the name stays in this buffer: lwIP keeps only the pointer
        sntp_init();                    // the first request within 5 s (random), then every hour
        cyw43_arch_lwip_end();
        started = true;
    } else if (started && !answers && w == WIFI_CONNECTED && last_wifi != WIFI_CONNECTED) {
        ntp_sync();                     // Wi-Fi is back and there is no time yet: ask now, not after SNTP's backoff
    }
    last_wifi = w;
    if (got) {
        uint32_t irq = save_and_disable_interrupts();
        uint32_t sec = got_sec, us = got_us, at = got_at;
        got = false;
        restore_interrupts(irq);
        uint32_t el = time_us_32() - at;
        us += el % 1000000u;
        sec += el / 1000000u + us / 1000000u;
        us %= 1000000u;
        bool first = answers == 0;
        systime_set_utc(sec, us, SYSTIME_NTP);
        answers++;
        last_ms = to_ms_since_boot(get_absolute_time());
        if (first) config_log("NTP: time from %s", server);
    }
}

void ntp_sync(void) {
    if (!started) return;
    cyw43_arch_lwip_begin();
    sntp_stop();
    sntp_init();
    cyw43_arch_lwip_end();
}

void ntp_print(void) {
    if (off) {
        sh_line("NTP", "off ([time] ntp=off)");
    } else if (!started) {
        sh_line("NTP", "%s, waiting for Wi-Fi", server);
    } else if (!answers) {
        sh_line("NTP", "%s, no answer yet", server);
    } else {
        sh_line("NTP", "%s, %lu answer%s, the last %lu s ago (the next an hour after it)", server,
                (unsigned long)answers, answers == 1 ? "" : "s", (unsigned long)((to_ms_since_boot(get_absolute_time()) - last_ms) / 1000));
    }
}
