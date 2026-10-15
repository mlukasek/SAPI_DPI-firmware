// Wi-Fi of the Pico 2 W, see wifi.h

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "ini.h"
#include "devio.h"
#include "wifi.h"

#define RETRY_FAST_MS 2000              // the first 3 retries
#define RETRY_SLOW_MS 60000             // then once a minute, for as long as it takes
#define QUIET_US 1000000u               // a retry waits until SAPI has left the emulated cards alone this long
#define POSTPONE_MAX_US 300000000u      // but not longer than 5 minutes

static volatile uint8_t state = WIFI_INIT;
static char ssid[64];
static int tries;                       // automatic retries after a failed connection
static bool retry;
static absolute_time_t retry_at;
static int last_link = -100;
static bool want;                       // connect by itself: the SD card had the SSID and password
static absolute_time_t gone_until;      // test 'wifi drop': until then the access point "is not there"
static uint32_t bus_count, bus_at;      // reads and writes of our ports, when they last changed
static uint32_t postponed;              // retries put off because SAPI was using the cards
static bool postponing;                 // the retry is due and waits for a quiet bus since due_at
static uint32_t due_at;

static void schedule(void) {
    retry_at = make_timeout_time_ms(tries < 3 ? RETRY_FAST_MS : RETRY_SLOW_MS);
    retry = true;
}

bool wifi_init(void) {
    state = WIFI_STARTING;
    if (cyw43_arch_init() != 0) {
        state = WIFI_NOT_SUPPORTED;
        return false;
    }
    cyw43_arch_enable_sta_mode();       // station = client of an access point
    // Power saving off: with the default the chip sleeps between beacons. Ping from the PC (step 14a): default
    // 18-171 ms (average 71), PERFORMANCE_PM average 66, NONE_PM 1-22 ms (average 2). Games over NET need short
    // delays; the DPI is powered from the bus. Set again after joining (wifi_poll): joining restores the default.
    cyw43_wifi_pm(&cyw43_state, CYW43_NONE_PM);
    state = WIFI_DISCONNECTED;
    return true;
}

static bool credentials(char *pw, size_t size) {
    static const char *const files[] = {"0:/DPI/SECRET.INI", "0:/DPI.INI"};    // new place first, then step 12
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        if (ini_get(files[i], "wifi", "ssid", ssid, sizeof(ssid)) && ini_get(files[i], "wifi", "password", pw, size)) {
            return true;
        }
    }
    ssid[0] = 0;
    return false;
}

bool wifi_auto(void) {
    if (state == WIFI_NOT_SUPPORTED) {
        return false;
    }
    static char pw[96];                 // static: the core 0 stack is small; wiped right after use
    if (!credentials(pw, sizeof(pw))) {
        memset(pw, 0, sizeof(pw));
        return false;
    }
    want = true;
    const char *join = time_reached(gone_until) ? ssid : "DPI-test-no-such-AP";
    int err = cyw43_arch_wifi_connect_async(join, pw, CYW43_AUTH_WPA2_AES_PSK);
    memset(pw, 0, sizeof(pw));
    state = err ? WIFI_ERROR : WIFI_CONNECTING;
    return err == 0;
}

void wifi_poll(void) {
    if (state == WIFI_NOT_SUPPORTED || state == WIFI_INIT || state == WIFI_STARTING) {
        return;
    }
    int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);     // includes "got an IP address"
    if (link != last_link) {
        last_link = link;
        if (link == CYW43_LINK_UP) {
            state = WIFI_CONNECTED;
            tries = 0;
            cyw43_wifi_pm(&cyw43_state, CYW43_NONE_PM);   // again: joining sets the default power saving
        } else if (link == CYW43_LINK_JOIN || link == CYW43_LINK_NOIP) {
            state = WIFI_CONNECTING;
        } else if (link < 0 || (link == CYW43_LINK_DOWN && want)) {
            // Failed, or the access point went away (router switched off or restarted): connect again by itself,
            // 3 times 2 s apart (after a hard restart of the Pico the first attempt always ends with "wrong
            // password": the AP still knows the old session, the second works), then once a minute.
            if (want) schedule();
            state = want && tries < 3 ? WIFI_CONNECTING : link < 0 ? WIFI_ERROR : WIFI_DISCONNECTED;
        } else {
            state = WIFI_DISCONNECTED;
        }
    }
    devio_stats_t d = devio_stats();
    uint32_t n = d.reads + d.writes;
    if (n != bus_count) {
        bus_count = n;
        bus_at = time_us_32();
    }
    if (retry && time_reached(retry_at)) {
        // Joining blocks core 0: SECRET.INI 3-5 ms, cyw43_arch_wifi_connect_async 14 ms, up to 41 ms after a
        // failed attempt (the driver waits for the chip's answers; measured 2026-10-15). A Z80 waiting for a RAM
        // disk block or an IDE sector meanwhile would wait that long (the devio watchdog gives up at 50 ms), so
        // the retry waits until SAPI has not touched our ports for a second; at most 5 minutes (a NET game
        // polls the repository all the time while it waits for the network).
        if (!postponing) due_at = time_us_32();
        postponing = true;
        if (time_us_32() - bus_at < QUIET_US && time_us_32() - due_at < POSTPONE_MAX_US) {
            retry_at = make_timeout_time_ms(QUIET_US / 1000);
            postponed++;
            return;
        }
        postponing = false;
        retry = false;
        if (link != CYW43_LINK_UP && link != CYW43_LINK_JOIN && link != CYW43_LINK_NOIP) {
            tries++;
            if (!wifi_auto()) schedule();       // the SD card is with the PC, or the chip refused: later
        }
    }
}

void wifi_drop(uint32_t s) {
    if (state == WIFI_NOT_SUPPORTED) return;
    gone_until = make_timeout_time_ms(s * 1000);
    tries = 0;
    cyw43_arch_lwip_begin();
    cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
    cyw43_arch_lwip_end();
}

uint8_t wifi_state(void) {
    return state;
}

// the repository's WIFISTATUS (93h) and INFO ask this (repo.c has a weak default for builds without Wi-Fi)
uint8_t repo_wifi_state(void) {
    return state;
}

const char *wifi_ssid(void) {
    return ssid;
}

void wifi_print_status(void) {
    static const char *const names[] = {"init", "starting", "connecting", "connected", "disconnected", "error",
                                        "not supported"};
    printf("wifi: %s", state <= WIFI_NOT_SUPPORTED ? names[state] : "?");
    if (ssid[0]) printf(", SSID '%s'", ssid);
    if (state == WIFI_NOT_SUPPORTED) {
        printf("\n");
        return;
    }
    int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
    printf(", link %d", link);
    if (retry) printf(", next attempt in %lld s", absolute_time_diff_us(get_absolute_time(), retry_at) / 1000000);
    if (!time_reached(gone_until)) printf(" (test: access point gone)");
    printf("\n");
    if (postponed) printf("  retries put off while SAPI used the cards: %lu\n", (unsigned long)postponed);
    if (link == CYW43_LINK_UP) {
        struct netif *n = &cyw43_state.netif[CYW43_ITF_STA];
        printf("IP %s", ip4addr_ntoa(netif_ip4_addr(n)));
        printf("  mask %s", ip4addr_ntoa(netif_ip4_netmask(n)));
        printf("  gateway %s", ip4addr_ntoa(netif_ip4_gw(n)));
        int32_t rssi = 0;
        if (cyw43_wifi_get_rssi(&cyw43_state, &rssi) == 0) printf("  RSSI %ld dBm", (long)rssi);
        printf("\n");
    }
}

static int scan_result(void *env, const cyw43_ev_scan_result_t *r) {
    (void)env;
    if (r) {
        printf("  %-32.*s  ch %2u  RSSI %4d dBm  %s\n", r->ssid_len, r->ssid, r->channel, r->rssi,
               r->auth_mode == 0 ? "open" : "secured");
    }
    return 0;
}

void wifi_scan(void) {
    if (state == WIFI_NOT_SUPPORTED) {
        printf("no Wi-Fi\n");
        return;
    }
    cyw43_wifi_scan_options_t opts = {0};
    if (cyw43_wifi_scan(&cyw43_state, &opts, NULL, scan_result) != 0) {
        printf("scan failed to start\n");
        return;
    }
    absolute_time_t end = make_timeout_time_ms(10000);
    while (cyw43_wifi_scan_active(&cyw43_state) && !time_reached(end)) {
        sleep_ms(50);
    }
    printf("scan done\n");
}
