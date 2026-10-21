// The PC side of an emulated serial line (DSM-1, DSP-1; 2026-10-17): the second USB COM port, a TCP server (telnet
// or raw), or both at once. With both, what the card sends goes to each side, what comes from either is taken,
// and a terminal is there (DCD, CTS) when one of them is connected: with the USB cable a terminal on the COM
// port, without it telnet over Wi-Fi, nothing to switch. 'lines' in the console shows who is on each line.
//
// The character set: SAPI writes Czech letters in KOI-8cs2 (C0h-FFh), a terminal on the PC shows UTF-8. With
// charset=utf-8 the telnet side converts both ways (koi8.c: one KOI-8cs2 byte is 2 bytes of UTF-8; a letter that
// KOI-8cs2 lacks comes to SAPI in its ASCII form). The USB COM port and raw stay byte for byte: XMODEM goes there.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "tcpser.h"

typedef struct {
    bool usb;                           // the second USB COM port
    tcpser_t *tcp;                      // a TCP server, NULL = none
    uint16_t tcp_port;
    bool telnet;
    bool utf8;                          // charset=utf-8: KOI-8cs2 <-> UTF-8 on the telnet side
    uint8_t in[4], in_n, in_need;       // a UTF-8 character from the terminal, being collected
    uint8_t out[8], out_n, out_i;       // its KOI-8cs2 bytes for SAPI
    char label[24];                     // "DSM-1 line A, 10h"
} serline_t;

// The DPI.INI value: usb | telnet:<port> | raw:<port> | none, or usb with one TCP side ("usb,telnet:2323").
// Opens what it can; a config_problem for what not (the USB port taken, a TCP port used twice, a wrong value).
void serline_open(serline_t *l, const char *section, const char *key, const char *value, const char *label);
// charset=<value> of the line: utf-8 (koi8 or none: as it is); after serline_open
void serline_charset(serline_t *l, const char *section, const char *key, const char *value);
bool serline_connected(serline_t *l);
void serline_write(serline_t *l, uint8_t b);
int serline_read(serline_t *l);                         // -1 = nothing
void serline_poll(serline_t *l);                        // main loop
void serline_side(serline_t *l, char *b, size_t n);     // "telnet 2324 (connected), USB COM port"
void serline_print_all(void);                           // console 'lines': one sh_line per line
int serline_count(void);                                // the lines, in the order 'lines' shows them
serline_t *serline_get(int i);                          // NULL past the end

// The DPI's own terminal (2026-10-21, docs/funkce/terminal.md): the web page (Terminal) and the MCP tool cpm, on
// one line at a time, beside its USB and TCP sides. What the card sends goes into a ring (a page lent from the
// pool while the terminal is used) with a running count, so each reader takes what came since its own count; the
// keys go to SAPI before the bytes of the other sides. While a client asked within SERLINE_TAP_IDLE_MS, the line
// has a terminal (DCD). Core 0.
#define SERLINE_TAP_IDLE_MS 15000u
// Takes the line (a new line: an empty ring). NULL, or why not: the page could not be lent now.
const char *serline_tap(serline_t *l);
serline_t *serline_tapped(void);                        // NULL = the terminal is on no line
uint32_t serline_tap_count(void);                       // bytes the card sent on the tapped line since it was taken
// The bytes from *from on (KOI-8cs2 as the card sent them), at most size; *from moves past them. lost: the ring had
// already dropped some of them (the reader came too late), the oldest kept follow.
size_t serline_tap_read(uint32_t *from, uint8_t *out, size_t size, bool *lost);
size_t serline_tap_keys(const uint8_t *b, size_t n);    // keys for SAPI: how many fitted
size_t serline_tap_room(void);                          // how many keys fit now
uint32_t serline_tap_quiet_ms(void);                    // since the card last sent a byte on the tapped line
void serline_tap_poll(void);                            // main loop: the page back after SERLINE_TAP_IDLE_MS x 4
