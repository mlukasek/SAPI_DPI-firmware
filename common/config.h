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
    bool ecmon_menu;            // [bus] ecmon_menu: SAPI switched on, the DPI-1 clears the ECMON signature (menu)
    uint8_t led;                // [bus] led: what the LED D3 of the DPI-1 shows (CONFIG_LED_*)
    bool repo_enable;           // [repo] enable
    uint8_t repo_port;          // [repo] port: data port = port + 1
    char relay_host[64];        // [net] relay = host[:port]
    uint16_t relay_port;
    bool relay_ws;              // [net] transport = ws | tcp
    uint8_t tcp_ip[4];          // [net] tcp_default = a.b.c.d:port (first TCPOPEN target, as Unicard TCPADDR)
    uint16_t tcp_port;
} dpi_config_t;

// [bus] led (2026-10-21): status = Wi-Fi connected on, connecting or no network slow blink, a problem (DPI.INI, the
// SD card) fast blink; wifi = on while connected; sapi = on while SAPI runs; off
enum { CONFIG_LED_STATUS, CONFIG_LED_WIFI, CONFIG_LED_SAPI, CONFIG_LED_OFF };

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
void config_print_log(bool log, bool all);      // the same; the log only its end (~120 lines) unless all
void config_log(const char *fmt, ...);          // console + /DPI/LOG.TXT (one line)
// Something in DPI.INI did not work (a wrong value, a port that collides, an image that is not there): logged as
// config_log, and kept, so that the web (a red bar) and 'status' show it until the next start.
void config_problem(const char *fmt, ...);
int config_problems(void);                      // how many since the start
void config_problem_drop(const char *prefix);   // the problems beginning with prefix are gone (a muted card back)
const char *config_problem_text(int i);         // the first CONFIG_PROBLEMS of them
#define CONFIG_PROBLEMS 8
// A TCP server port for who ("DSM-1 line A, 10h"): false and a problem when another one has it already. who
// stays valid (a literal or a static).
bool config_tcp_port(uint16_t port, const char *who);
bool config_password_set(void);                 // [web] password in SECRET.INI (web and telnet)
bool config_password_ok(const char *given);     // true also when no password is set
