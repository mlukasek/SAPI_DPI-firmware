// Wi-Fi of the Pico 2 W (CYW43), core 0 (step 14). From step 12_wifi.
//
// The SSID and password come from the SD card: /DPI/SECRET.INI [wifi] ssid, password (docs/konfigurace.md), and
// until the password moves there, from the old /DPI.INI of step 12. Nothing here ever prints the password.
// More networks: ssid0, password0 ... ssid9, password9 after ssid; tried in this order, the DPI stays with the first that
// connects.
// At 250 MHz the CYW43 needs CYW43_PIO_CLOCK_DIV_INT=3 (SPI about 42 MHz; the chip allows 50 MHz).

#pragma once

#include <stdbool.h>
#include <stdint.h>

// States as MZPico (CloudWifiState), also the answer of the repository command WIFISTATUS (93h)
enum {
    WIFI_INIT = 0, WIFI_STARTING, WIFI_CONNECTING, WIFI_CONNECTED, WIFI_DISCONNECTED, WIFI_ERROR, WIFI_NOT_SUPPORTED
};

bool wifi_init(void);                   // CYW43 on, station mode; false = no Wi-Fi (state NOT_SUPPORTED)
bool wifi_auto(void);                   // connect in the background with the networks from the SD card, from the first
void wifi_fake(const char *ssid, const char *pw);   // test: a network in front of the list (NULL / "" = none)
void wifi_poll(void);                   // main loop: state; after a failure or a lost access point it connects again
                                        // (rounds over the networks: 3 times 2 s apart, then once a minute); checks a link that is up
                                        // (group frames, ping of the gateway) and connects again when it is dead;
                                        // joined without an address for 30 s: leaves and joins again
void wifi_watch(const char *what, uint32_t s);  // test of the checks: "<ip>" pings it every s seconds (default 10),
                                        // "deaf" ignores group frames, quiet after s seconds (60);
                                        // "nodhcp": the next s joins (1) get no address; NULL = as normal
bool wifi_take_restart(void);           // the checks want a restart of the DPI (main loop: 'dpi restart')
void wifi_drop(uint32_t s);             // test: leave the access point and pretend for s seconds it is gone
uint8_t wifi_state(void);               // safe from core 1 (one volatile byte)
const char *wifi_ssid(void);            // SSID being used ("" = none)
const char *wifi_ip(void);              // IP address once connected, else ""
void wifi_print_status(void);           // link, IP address, gateway, RSSI
void wifi_scan(void);                   // access points in range (blocks up to 10 s)

// 'wifi add' and 'wifi forget' (2026-12-05, the USB console only): the networks of /DPI/SECRET.INI [wifi]
typedef struct {
    char ssid[33];
    int16_t rssi;                       // the strongest of its access points
    uint8_t channel;                    // of that one
    bool open;                          // without a password (not supported yet)
    uint8_t aps;                        // access points (BSSIDs) of the network
    uint16_t chans;                     // their channels, bit n = channel n
} wifi_ap_t;
int wifi_scan_list(wifi_ap_t *out, int max);    // networks in range, each once, the strongest first; -1 = no scan
int wifi_scan_hidden(void);             // hidden access points of the last scan (no name)
void wifi_print_aps(const wifi_ap_t *a, int n, bool numbered);   // the list as 'wifi scan' and 'wifi add' show it
const char *wifi_save(const char *ssid, const char *password, char *key, size_t ksize);  // NULL = saved as key
const char *wifi_forget(const char *name, char *key, size_t ksize);                     // NULL = key removed
int wifi_rssi(void);                    // dBm, 0 = not connected
const char *wifi_host(void);            // the name in the network (DPI.INI [web] name, default dpi): DHCP, mDNS
void wifi_mdns_http(uint16_t port);     // before Wi-Fi is up: announce the web page over mDNS (_http._tcp)
