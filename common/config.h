// Configuration of the DPI on the SD card (step 15, docs/konfigurace.md), core 0 (FatFs).
//
//   /DPI/DPI.INI      settings: [bus], [repo], [net] (later [bench], [card.*]); created with defaults if missing
//   /DPI/SECRET.INI   secrets: [wifi] ssid, password. Hidden from the Repository API, never printed.
//   /DPI/LOG.TXT      configuration errors and notes (config_log)
//
// The old /DPI.INI of step 12 (Wi-Fi password in the root) is moved to /DPI/SECRET.INI by renaming the file: its
// content is never read for that.

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define CONFIG_PATH "0:/DPI/DPI.INI"
#define SECRET_INI  "0:/DPI/SECRET.INI"
#define LOG_PATH    "0:/DPI/LOG.TXT"

typedef struct {
    bool dram;                  // [bus] dram: DRAM refreshed by the Z80 in the rack (WAIT limit, from step 16)
    bool repo_enable;           // [repo] enable
    uint8_t repo_port;          // [repo] port: data port = port + 1
    char relay_host[64];        // [net] relay = host[:port]
    uint16_t relay_port;
    bool relay_ws;              // [net] transport = ws | tcp
    uint8_t tcp_ip[4];          // [net] tcp_default = a.b.c.d:port (first TCPOPEN target, as Unicard TCPADDR)
    uint16_t tcp_port;
} dpi_config_t;

extern dpi_config_t dpi_config;

// After the SD card is mounted, before the devices start: moves the old /DPI.INI, creates /DPI/DPI.INI if missing,
// reads it into dpi_config (defaults for anything missing or wrong, each problem logged). false = no SD card
// (dpi_config keeps the defaults).
bool config_load(bool sd);

// [section] key of /DPI/DPI.INI without an inline comment; false if missing (cards of step 17+ read their sections)
bool config_get(const char *section, const char *key, char *out, size_t size);
// a number: B0h, 0xB0 or $B0 is hex, digits alone are decimal; false if not a number up to max
bool config_num(const char *v, uint32_t max, uint32_t *out);

void config_print(void);                        // console: the values in use
void config_print_file(bool log);               // console: /DPI/DPI.INI, or /DPI/LOG.TXT (never SECRET.INI)
void config_log(const char *fmt, ...);          // console + /DPI/LOG.TXT (one line)
bool config_password_set(void);                 // [web] password in SECRET.INI (web and telnet)
bool config_password_ok(const char *given);     // true also when no password is set
