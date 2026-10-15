// DPI firmware, step 12 (side step): Wi-Fi of the Pico 2 W - scan, connect, DHCP, DNS
//
// What to try here:
//  - the CYW43 Wi-Fi chip with the lwIP network stack (pico_cyw43_arch_lwip_threadsafe_background:
//    lwIP runs in the background from interrupts, our code wraps lwIP calls in cyw43_arch_lwip_begin/end)
//  - scanning for access points, connecting with WPA2, getting an address by DHCP, a DNS lookup
//  - a password typed at run time: never in the source, the repo, a file or the flash. It is entered in the
//    terminal (shown as '*'), used once and wiped from RAM.
// The bus pins stay passive inputs in this step.
//
// Commands (type into the terminal, finish with Enter):
//   scan              list the access points in range
//   wifi <ssid>       connect; asks for the password (not echoed)
//   status            link state, IP address, gateway, RSSI
//   dns <name>        resolve a host name (shows that DNS and the way to the internet work)
//   off               disconnect
//   pins              bus pins (passive)

#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "lwip/netif.h"
#include "lwip/dns.h"
#include "lwip/ip4_addr.h"
#include "dpi_bus.h"
#include "console.h"

static void print_help(void) {
    printf("\nDPI step 12: Wi-Fi (scan, connect, DHCP, DNS)\n");
    printf("  scan          access points in range\n");
    printf("  wifi <ssid>   connect, the password is asked for and not shown\n");
    printf("  status        link, IP address, gateway, RSSI\n");
    printf("  dns <name>    resolve a host name\n");
    printf("  off           disconnect\n");
    printf("  pins          bus pins (passive)\n");
}

// ---- scan ----

static int scan_result(void *env, const cyw43_ev_scan_result_t *r) {
    (void)env;
    if (r) {
        printf("  %-32.*s  ch %2u  RSSI %4d dBm  %s\n", r->ssid_len, r->ssid, r->channel, r->rssi,
               r->auth_mode == 0 ? "open" : "secured");
    }
    return 0;
}

static void cmd_scan(void) {
    cyw43_wifi_scan_options_t opts = {0};
    if (cyw43_wifi_scan(&cyw43_state, &opts, NULL, scan_result) != 0) {
        printf("scan failed to start\n");
        return;
    }
    printf("scanning...\n");
    absolute_time_t end = make_timeout_time_ms(10000);
    while (cyw43_wifi_scan_active(&cyw43_state) && !time_reached(end)) {
        sleep_ms(50);
    }
    printf("scan done (the same AP may show up more than once)\n");
}

// ---- connect: the password is read here, character by character, and wiped afterwards ----

static void read_secret(char *buf, size_t size) {
    size_t len = 0;
    printf("password: ");
    while (true) {
        int c = getchar_timeout_us(100000);
        if (c == PICO_ERROR_TIMEOUT) {
            continue;
        }
        if (c == '\r' || c == '\n') {
            break;
        }
        if ((c == '\b' || c == 0x7F) && len > 0) {
            len--;
            printf("\b \b");
        } else if (c >= ' ' && c < 0x7F && len < size - 1) {
            buf[len++] = (char)c;
            putchar('*');               // never the character itself
        }
    }
    buf[len] = '\0';
    printf("\n");
}

static void print_status(void) {
    int link = cyw43_wifi_link_status(&cyw43_state, CYW43_ITF_STA);
    const char *names[] = {"down", "joining", "no IP yet", "up"};
    printf("link: %s (%d)\n", (link >= 0 && link <= 3) ? names[link] : "failed", link);
    if (link == CYW43_LINK_UP) {
        struct netif *n = &cyw43_state.netif[CYW43_ITF_STA];
        printf("IP %s", ip4addr_ntoa(netif_ip4_addr(n)));
        printf("  mask %s", ip4addr_ntoa(netif_ip4_netmask(n)));
        printf("  gateway %s\n", ip4addr_ntoa(netif_ip4_gw(n)));
        int32_t rssi = 0;
        if (cyw43_wifi_get_rssi(&cyw43_state, &rssi) == 0) {
            printf("RSSI %ld dBm\n", (long)rssi);
        }
    }
}

static void cmd_wifi(const char *ssid) {
    static char password[96];
    if (!ssid) {
        printf("usage: wifi <ssid>\n");
        return;
    }
    read_secret(password, sizeof(password));
    printf("connecting to '%s' (WPA2), up to 30 s...\n", ssid);
    absolute_time_t t0 = get_absolute_time();
    int err = cyw43_arch_wifi_connect_timeout_ms(ssid, password, CYW43_AUTH_WPA2_AES_PSK, 30000);
    memset(password, 0, sizeof(password));      // the password is not needed any more
    int64_t ms = absolute_time_diff_us(t0, get_absolute_time()) / 1000;
    if (err) {
        printf("connect failed (%d) after %lld ms: wrong password, SSID, or out of range\n", err, ms);
        return;
    }
    printf("connected in %lld ms\n", ms);
    print_status();
}

// ---- DNS ----

static volatile bool dns_done;
static ip_addr_t dns_result;
static volatile bool dns_ok;

static void dns_found(const char *name, const ip_addr_t *addr, void *arg) {
    (void)name;
    (void)arg;
    dns_ok = addr != NULL;
    if (addr) {
        dns_result = *addr;
    }
    dns_done = true;
}

static void cmd_dns(const char *name) {
    if (!name) {
        printf("usage: dns <name>\n");
        return;
    }
    dns_done = dns_ok = false;
    cyw43_arch_lwip_begin();                    // lwIP runs in the background: lock it for our call
    err_t e = dns_gethostbyname(name, &dns_result, dns_found, NULL);
    cyw43_arch_lwip_end();
    if (e == ERR_OK) {
        dns_done = dns_ok = true;               // was in the cache
    } else if (e != ERR_INPROGRESS) {
        printf("dns_gethostbyname error %d (not connected?)\n", e);
        return;
    }
    absolute_time_t end = make_timeout_time_ms(5000);
    while (!dns_done && !time_reached(end)) {
        sleep_ms(10);
    }
    if (dns_ok) {
        printf("%s = %s\n", name, ipaddr_ntoa(&dns_result));
    } else {
        printf("%s: no answer\n", name);
    }
}

static void execute(char *line) {
    char *cmd = strtok(line, " ");
    char *a1 = strtok(NULL, " ");

    if (cmd == NULL) {
        return;
    } else if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "scan") == 0) {
        cmd_scan();
    } else if (strcmp(cmd, "wifi") == 0) {
        cmd_wifi(a1);
    } else if (strcmp(cmd, "status") == 0) {
        print_status();
    } else if (strcmp(cmd, "dns") == 0) {
        cmd_dns(a1);
    } else if (strcmp(cmd, "off") == 0) {
        cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
        printf("disconnected\n");
    } else if (strcmp(cmd, "pins") == 0) {
        dpi_bus_print(dpi_bus_read());
    } else {
        printf("unknown command '%s', try help\n", cmd);
    }
}

int main(void) {
    dpi_bus_init_passive();         // the bus is not used in this step, all pins stay inputs

    stdio_init_all();
    if (cyw43_arch_init() != 0) {
        printf("cyw43_arch_init failed\n");
        while (true) {
            tight_loop_contents();
        }
    }
    cyw43_arch_enable_sta_mode();   // station = client of an access point

    bool led = false;
    absolute_time_t next_blink = get_absolute_time();
    while (true) {
        if (time_reached(next_blink)) {
            led = !led;
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led);
            next_blink = delayed_by_ms(next_blink, 500);
        }
        console_poll(print_help, execute);
    }
}
