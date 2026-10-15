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
//   auto              connect with ssid/password from DPI.INI on the SD card (done at start too)
//   fput <name> <len> / fdata <hex> <sum> / fclose   write a file to the SD card (tools/sdput.py);
//                     the content is never printed back
//   ls [dir]          SD card directory
//   pins              bus pins (passive)
//
// DPI.INI on the SD card (the author keeps it in E:\SAPI_GIT\secret.ini, outside the repos):
//   [wifi]
//   ssid=...
//   password=...

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "lwip/netif.h"
#include "lwip/dns.h"
#include "lwip/ip4_addr.h"
#include "ff.h"
#include "f_util.h"
#include "hw_config.h"
#include "sd_card.h"
#include "dpi_bus.h"
#include "console.h"

static bool mounted;

static bool sd_mount(void) {
    if (mounted) {
        return true;
    }
    if (!sd_init_driver()) {
        return false;
    }
    sd_card_t *card = sd_get_by_num(0);
    mounted = f_mount(&card->state.fatfs, "0:", 1) == FR_OK;
    return mounted;
}

static void print_help(void) {
    printf("\nDPI step 12: Wi-Fi (scan, connect, DHCP, DNS)\n");
    printf("  scan          access points in range\n");
    printf("  wifi <ssid>   connect, the password is asked for and not shown\n");
    printf("  status        link, IP address, gateway, RSSI\n");
    printf("  dns <name>    resolve a host name\n");
    printf("  off           disconnect\n");
    printf("  auto          connect with [wifi] ssid/password from DPI.INI on the SD card\n");
    printf("  fput/fdata/fclose  write a file to the SD card (tools/sdput.py), content never shown\n");
    printf("  ls [dir]      SD card directory\n");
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
    int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);   // includes "got an IP address"
    const char *names[] = {"down", "joining", "no IP yet", "up"};
    const char *bad = link == CYW43_LINK_BADAUTH ? "wrong password" : link == CYW43_LINK_NONET ? "network not found"
                      : "failed";
    printf("link: %s (%d)\n", (link >= 0 && link <= 3) ? names[link] : bad, link);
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

// ---- DPI.INI: [wifi] ssid / password, automatic connection ----

// Reads key from section in the INI file into out. Simple parser: "[section]", "key=value", ';' or '#' comments.
static bool ini_get(const char *path, const char *section, const char *key, char *out, size_t size) {
    FIL f;
    if (!sd_mount() || f_open(&f, path, FA_READ) != FR_OK) {
        return false;
    }
    char line[160];
    bool in_section = false, found = false;
    while (!found && f_gets(line, sizeof(line), &f)) {
        char *p = line + strspn(line, " \t");
        p[strcspn(p, "\r\n")] = '\0';
        if (*p == ';' || *p == '#' || *p == '\0') {
            continue;
        }
        if (*p == '[') {
            char *end = strchr(p, ']');
            in_section = end && (size_t)(end - p - 1) == strlen(section) && strncmp(p + 1, section, strlen(section)) == 0;
            continue;
        }
        char *eq = strchr(p, '=');
        if (in_section && eq) {
            char *k_end = eq;
            while (k_end > p && (k_end[-1] == ' ' || k_end[-1] == '\t')) {
                k_end--;
            }
            if ((size_t)(k_end - p) == strlen(key) && strncmp(p, key, strlen(key)) == 0) {
                char *v = eq + 1 + strspn(eq + 1, " \t");
                char *v_end = v + strlen(v);
                while (v_end > v && (v_end[-1] == ' ' || v_end[-1] == '\t')) {
                    v_end--;
                }
                *v_end = '\0';
                size_t vl = strlen(v);
                if (vl >= 2 && ((v[0] == '"' && v[vl - 1] == '"') || (v[0] == '\'' && v[vl - 1] == '\''))) {
                    v[vl - 1] = '\0';               // value in quotes: "..." or '...'
                    v++;
                }
                strncpy(out, v, size - 1);
                out[size - 1] = '\0';
                found = true;
            }
        }
    }
    memset(line, 0, sizeof(line));          // the line may have held the password
    f_close(&f);
    return found;
}

static char auto_ssid[64];
static int auto_tries;                  // automatic retries after a failed connection (main loop)
static bool auto_retry;
static absolute_time_t auto_retry_at;

// start connecting in the background (cyw43_arch_wifi_connect_async), the main loop reports the result
static void cmd_auto(void) {
    char password[96];
    if (!ini_get("0:/DPI.INI", "wifi", "ssid", auto_ssid, sizeof(auto_ssid)) ||
        !ini_get("0:/DPI.INI", "wifi", "password", password, sizeof(password))) {
        printf("DPI.INI with [wifi] ssid and password not found on the SD card\n");
        memset(password, 0, sizeof(password));
        return;
    }
    int err = cyw43_arch_wifi_connect_async(auto_ssid, password, CYW43_AUTH_WPA2_AES_PSK);
    memset(password, 0, sizeof(password));
    printf("connecting to '%s' from DPI.INI in the background%s\n", auto_ssid, err ? " FAILED to start" : "...");
}

// What the password from DPI.INI looks like, WITHOUT showing it: length and kinds of characters only.
static void cmd_inicheck(void) {
    char ssid[64], pw[96];
    bool has_ssid = ini_get("0:/DPI.INI", "wifi", "ssid", ssid, sizeof(ssid));
    bool has_pw = ini_get("0:/DPI.INI", "wifi", "password", pw, sizeof(pw));
    printf("ssid: %s\n", has_ssid ? ssid : "(missing)");
    if (has_pw) {
        size_t n = strlen(pw);
        unsigned spaces = 0, quotes = 0, nonprint = 0, nonascii = 0, digits = 0, letters = 0, other = 0;
        for (size_t i = 0; i < n; i++) {
            unsigned char c = (unsigned char)pw[i];
            if (c == ' ' || c == '\t') spaces++;
            else if (c == '"' || c == '\'') quotes++;
            else if (c >= 0x80) nonascii++;
            else if (c < 0x20 || c == 0x7F) nonprint++;
            else if (c >= '0' && c <= '9') digits++;
            else if ((c | 0x20) >= 'a' && (c | 0x20) <= 'z') letters++;
            else other++;
        }
        printf("password: %u characters (letters %u, digits %u, other printable %u, spaces %u, quotes %u, "
               "control %u, non-ASCII %u)\n", (unsigned)n, letters, digits, other, spaces, quotes, nonprint, nonascii);
    } else {
        printf("password: (missing)\n");
    }
    memset(pw, 0, sizeof(pw));
}

// ---- writing a file to the SD card from the PC (tools/sdput.py); the content is never printed ----

static FIL put_file;
static bool put_open;
static uint32_t put_expected, put_written;

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static void cmd_fput(const char *name, const char *len) {
    char path[64];
    if (!name || !len) {
        printf("ERR usage\n");
        return;
    }
    if (put_open) {
        f_close(&put_file);
        put_open = false;
    }
    snprintf(path, sizeof(path), "0:/%s", name);
    if (!sd_mount() || f_open(&put_file, path, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) {
        printf("ERR open\n");
        return;
    }
    put_open = true;
    put_expected = (uint32_t)strtoul(len, NULL, 10);
    put_written = 0;
    printf("OK\n");
}

static void cmd_fdata(const char *hex, const char *sum) {
    static uint8_t buf[256];
    size_t hl = hex ? strlen(hex) : 0;
    if (!put_open || !sum || hl == 0 || hl % 2 || hl > 512) {
        printf("ERR data\n");
        return;
    }
    uint8_t s = 0;
    for (size_t i = 0; i < hl / 2; i++) {
        int h = hexval(hex[2 * i]), l = hexval(hex[2 * i + 1]);
        if (h < 0 || l < 0) {
            printf("ERR hex\n");
            return;
        }
        buf[i] = (uint8_t)(h * 16 + l);
        s += buf[i];
    }
    if (s != (uint8_t)strtoul(sum, NULL, 16)) {
        printf("ERR checksum\n");
        return;
    }
    UINT w;
    if (f_write(&put_file, buf, (UINT)(hl / 2), &w) != FR_OK || w != hl / 2) {
        printf("ERR write\n");
        return;
    }
    put_written += w;
    memset(buf, 0, sizeof(buf));
    printf("OK\n");
}

static void cmd_fclose(void) {
    if (!put_open) {
        printf("ERR not open\n");
        return;
    }
    f_close(&put_file);
    put_open = false;
    printf("%s %lu bytes\n", put_written == put_expected ? "OK" : "ERR size", (unsigned long)put_written);
}

static void cmd_ls(const char *dir) {
    DIR d;
    FILINFO fi;
    char p[64];
    snprintf(p, sizeof(p), "0:/%s", dir ? dir : "");
    if (!sd_mount() || f_opendir(&d, p) != FR_OK) {
        printf("cannot open %s\n", p);
        return;
    }
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        printf("  %-44s %10lu%s\n", fi.fname, (unsigned long)fi.fsize, (fi.fattrib & AM_DIR) ? "  <DIR>" : "");
    }
    f_closedir(&d);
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
    char *a2 = strtok(NULL, " ");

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
    } else if (strcmp(cmd, "auto") == 0) {
        cmd_auto();
    } else if (strcmp(cmd, "inicheck") == 0) {
        cmd_inicheck();
    } else if (strcmp(cmd, "fput") == 0) {
        cmd_fput(a1, a2);
    } else if (strcmp(cmd, "fdata") == 0) {
        cmd_fdata(a1, a2);
    } else if (strcmp(cmd, "fclose") == 0) {
        cmd_fclose();
    } else if (strcmp(cmd, "echo") == 0) {
        console_set_echo(!(a1 && strcmp(a1, "off") == 0));
    } else if (strcmp(cmd, "ls") == 0) {
        cmd_ls(a1);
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
    cmd_auto();                     // connect with DPI.INI if it is on the SD card (nobody sees this first message)

    bool led = false;
    int last_link = -100;
    absolute_time_t next_blink = get_absolute_time();
    while (true) {
        if (time_reached(next_blink)) {
            led = !led;
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led);
            next_blink = delayed_by_ms(next_blink, 500);
        }
        // report changes of the Wi-Fi link (the background connection from DPI.INI)
        int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
        if (link != last_link) {
            if (stdio_usb_connected() && (link == CYW43_LINK_UP || link < 0)) {
                printf("\n[wifi] ");
                print_status();
            }
            if (link < 0 && auto_ssid[0] && auto_tries < 3) {
                // a failed automatic connection is tried again in 2 s: after a hard restart of the Pico the first
                // attempt always ends with "wrong password" (the AP still knows the old session), the second works
                auto_retry_at = make_timeout_time_ms(2000);
                auto_retry = true;
            }
            last_link = link;
        }
        if (auto_retry && time_reached(auto_retry_at)) {
            auto_retry = false;
            auto_tries++;
            cmd_auto();
        }
        console_poll(print_help, execute);
    }
}
