// Wi-Fi of the Pico 2 W, see wifi.h

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "ini.h"
#include "wifi.h"
#include "board.h"
#include "shell.h"
#include "config.h"
#include "lwip/apps/mdns.h"
#include "cards.h"

#define RETRY_FAST_MS 2000              // the first 3 retries
#define RETRY_SLOW_MS 60000             // then once a minute, for as long as it takes

static volatile uint8_t state = WIFI_INIT;
static char ssid[64];
static int tries;                       // automatic retries after a failed connection
static bool retry;
static absolute_time_t retry_at;
static int last_link = -100;
static bool want;                       // connect by itself: the SD card had the SSID and password
static absolute_time_t gone_until;      // test 'wifi drop': until then the access point "is not there"

static void schedule(void) {
    retry_at = make_timeout_time_ms(tries < 3 ? RETRY_FAST_MS : RETRY_SLOW_MS);
    retry = true;
}

static uint32_t join_ms, noip_ms;       // when the first connection began joining, and got its link
static char host[24] = "dpi";          // DPI.INI [web] name
static char name_[28];                  // the name in use: host, or host-2, host-3 ... when host is taken
static char service[40];                // the instance name of the web page: "DPI-1L dpi" (DPI_BOARD_NAME)
static uint16_t http_port;
static bool mdns_on;
static s8_t http_slot = -1;
static uint8_t name_no = 1;
static volatile uint8_t conflict;       // lwIP found the name (1) or the service name (2) taken by another device

// lwIP context: only tell the main loop (mdns_poll)
static void mdns_result(struct netif *n, u8_t result, s8_t slot) {
    (void)n;
    if (result == MDNS_PROBING_CONFLICT) conflict |= slot == 0 ? 1 : 2;
}

// mDNS once the first link is up: the name name_.local and the web page as a service (_http._tcp). Then lwIP
// follows the link by itself (MDNS_RESP_USENETIF_EXTCALLBACK). 2026-10-16 it was started at wifi_init without
// LWIP_NUM_NETIF_CLIENT_DATA (lwipopts.h) and stopped the firmware.
static void mdns_start(void) {
    if (mdns_on) return;
    mdns_on = true;
    struct netif *n = &cyw43_state.netif[CYW43_ITF_STA];
    snprintf(service, sizeof(service), DPI_BOARD_NAME " %s", name_);
    cyw43_arch_lwip_begin();
    mdns_resp_register_name_result_cb(mdns_result);
    mdns_resp_init();
    if (mdns_resp_add_netif(n, name_) == ERR_OK && http_port) {
        http_slot = mdns_resp_add_service(n, service, "_http", DNSSD_PROTO_TCP, http_port, NULL, NULL);
    }
    cyw43_arch_lwip_end();
}

// Another device has the name (a second DPI in the network with the same [web] name): lwIP stops and leaves
// the choice to us (a TODO in its mdns.c), so it would answer to no name at all. Take host-2, host-3 ... as
// printers do; DPI.INI stays as it is, the next start tries host again.
static void mdns_poll(void) {
    uint8_t c = conflict;
    if (!c || !mdns_on) return;
    conflict = 0;
    struct netif *n = &cyw43_state.netif[CYW43_ITF_STA];
    if (c & 1) {
        if (name_no >= 99) return;
        char old[sizeof(name_)];
        snprintf(old, sizeof(old), "%s", name_);
        snprintf(name_, sizeof(name_), "%s-%u", host, (unsigned)++name_no);
        snprintf(service, sizeof(service), DPI_BOARD_NAME " %s", name_);
        config_log("mDNS: the name %s.local is taken in the network, now %s.local", old, name_);
        cyw43_arch_lwip_begin();
        netif_set_hostname(n, name_);       // DHCP: from the next lease
        mdns_resp_rename_netif(n, name_);
        if (http_slot >= 0) mdns_resp_rename_service(n, (u8_t)http_slot, service);
        cyw43_arch_lwip_end();
    } else if (http_slot >= 0) {            // only the service name: another device announces "DPI-1L <name>"
        snprintf(service, sizeof(service), DPI_BOARD_NAME " %s (%u)", name_, (unsigned)++name_no);
        cyw43_arch_lwip_begin();
        mdns_resp_rename_service(n, (u8_t)http_slot, service);
        cyw43_arch_lwip_end();
    }
}

void wifi_mdns_http(uint16_t port) {
    http_port = port;
}

bool wifi_init(void) {
    state = WIFI_STARTING;
    if (cyw43_arch_init() != 0) {
        state = WIFI_NOT_SUPPORTED;
        return false;
    }
    cyw43_arch_enable_sta_mode();       // station = client of an access point
    // The name in the network: the DHCP host name (a router that keeps a DNS of its clients then knows it,
    // http://dpi) and mDNS (http://dpi.local), see mdns_start().
    char v[24];
    if (config_get("web", "name", v, sizeof(v)) && v[0]) snprintf(host, sizeof(host), "%s", v);
    snprintf(name_, sizeof(name_), "%s", host);
    cyw43_arch_lwip_begin();
    netif_set_hostname(&cyw43_state.netif[CYW43_ITF_STA], name_);
    cyw43_arch_lwip_end();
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
    mdns_poll();                        // a name taken by another device: the next one
    int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);     // includes "got an IP address"
    if (link != last_link) {
        uint32_t ms = to_ms_since_boot(get_absolute_time());
        if (link == CYW43_LINK_JOIN && !join_ms) join_ms = ms;              // the phases of the first connection
        if (link == CYW43_LINK_NOIP && !noip_ms) noip_ms = ms;
        last_link = link;
        if (link == CYW43_LINK_UP) {
            state = WIFI_CONNECTED;
            static bool told;                   // once: how long the start took, on which try (2026-10-17: 6.1 s,
            if (!told) {                        // joining 2.9 s with the scan and WPA2, DHCP 1.9 s, try 1)
                told = true;
                uint32_t ms = to_ms_since_boot(get_absolute_time());
                config_log("Wi-Fi: connected %lu ms after the start (joining %lu ms, DHCP %lu ms), try %d", (unsigned long)ms,
                           (unsigned long)(noip_ms && join_ms ? noip_ms - join_ms : 0),
                           (unsigned long)(noip_ms ? ms - noip_ms : 0), tries + 1);
            }
            tries = 0;
            mdns_start();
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
    if (retry && time_reached(retry_at)) {
        // A try blocks core 0: SECRET.INI 3-5 ms, cyw43_arch_wifi_connect_async 14 ms, up to 41 ms after a failed
        // try (the driver waits for the chip's answers; measured 2026-10-15). Core 1 answers the Z80 as before;
        // only a Z80 waiting for core 0 (a RAM disk block, a repository command) waits that much longer, once a
        // minute while there is no network. The devio watchdog does not fire: its 50 ms count from the moment
        // core 0 sees the waiting cycle, and core 0 serves it in the same pass. With DRAM ([bus] dram, not yet)
        // such a long WAIT would matter, as other long WAITs do.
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

const char *wifi_ip(void) {
    if (state == WIFI_NOT_SUPPORTED || cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA) != CYW43_LINK_UP) {
        return "";
    }
    return ip4addr_ntoa(netif_ip4_addr(&cyw43_state.netif[CYW43_ITF_STA]));
}

void wifi_print_status(void) {
    static const char *const names[] = {"starting", "starting", "connecting", "connected", "not connected", "error",
                                        "not supported"};
    const char *name = state <= WIFI_NOT_SUPPORTED ? names[state] : "?";
    bool up = state == WIFI_CONNECTED;
    sh_head("Wi-Fi", "%s%s%s", up ? sh_green() : (state >= WIFI_DISCONNECTED ? sh_red() : ""), name, sh_off());
    if (state == WIFI_NOT_SUPPORTED) return;
    sh_line("network", "%s", ssid[0] ? ssid : "none ([wifi] ssid in /DPI/SECRET.INI)");
    int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
    if (link == CYW43_LINK_UP) {
        struct netif *n = &cyw43_state.netif[CYW43_ITF_STA];
        sh_line("IP", "%s", ip4addr_ntoa(netif_ip4_addr(n)));
        if (strcmp(name_, host)) sh_line("name", "%s%s.local%s (%s.local is taken by another device)", sh_red(), name_, sh_off(), host);
        else sh_line("name", "%s.local", name_);
        char mask[16];                  // ip4addr_ntoa has one buffer
        snprintf(mask, sizeof(mask), "%s", ip4addr_ntoa(netif_ip4_netmask(n)));
        sh_line("mask", "%s, gateway %s", mask, ip4addr_ntoa(netif_ip4_gw(n)));
        int32_t rssi = 0;
        if (cyw43_wifi_get_rssi(&cyw43_state, &rssi) == 0) {
            sh_line("signal", "%ld dBm (%s)", (long)rssi, rssi >= -60 ? "good" : rssi >= -75 ? "fair" : "weak");
        }
    }
    if (retry) sh_line("next try", "in %lld s", absolute_time_diff_us(get_absolute_time(), retry_at) / 1000000);
    if (!time_reached(gone_until)) sh_line("test", "the access point is gone ('wifi drop')");
    if (sh_detail()) sh_line("link", "%d (cyw43)", link);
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
        dpi_serve_ms(50);                   // up to 10 s: the emulated cards go on meanwhile
    }
    printf("scan done\n");
}

int wifi_rssi(void) {
    int32_t rssi = 0;
    if (state != WIFI_CONNECTED || cyw43_wifi_get_rssi(&cyw43_state, &rssi) != 0) return 0;
    return (int)rssi;
}

const char *wifi_host(void) {
    return name_[0] ? name_ : host;
}

