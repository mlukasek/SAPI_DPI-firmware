// Wi-Fi of the Pico 2 W, see wifi.h

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "ini.h"
#include "wifi.h"

static volatile uint8_t state = WIFI_INIT;
static char ssid[64];
static int tries;                       // automatic retries after a failed connection
static bool retry;
static absolute_time_t retry_at;
static int last_link = -100;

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
    int err = cyw43_arch_wifi_connect_async(ssid, pw, CYW43_AUTH_WPA2_AES_PSK);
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
        } else if (link < 0) {
            // A failed automatic connection is tried again in 2 s: after a hard restart of the Pico the first
            // attempt always ends with "wrong password" (the AP still knows the old session), the second works.
            if (ssid[0] && tries < 3) {
                retry_at = make_timeout_time_ms(2000);
                retry = true;
                state = WIFI_CONNECTING;
            } else {
                state = WIFI_ERROR;
            }
        } else {
            state = WIFI_DISCONNECTED;
        }
    }
    if (retry && time_reached(retry_at)) {
        retry = false;
        tries++;
        wifi_auto();
    }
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
    printf(", link %d\n", link);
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
