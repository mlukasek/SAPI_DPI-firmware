// The PC side of an emulated serial line (DSM-1, DSP-1; 2026-10-17): the second USB COM port, a TCP server (telnet
// or raw), or both at once. With both, what the card sends goes to each side, what comes from either is taken,
// and a terminal is there (DCD, CTS) when one of them is connected: with the USB cable a terminal on the COM
// port, without it telnet over Wi-Fi, nothing to switch. 'lines' in the console shows who is on each line.
//
// The character set: SAPI writes Czech letters in KOI-8cs2 (C0h-FFh), a terminal on the PC shows UTF-8. With
// charset=utf-8 the telnet side converts both ways (koi8.c: one KOI-8cs2 byte is 2 bytes of UTF-8; a letter that
// KOI-8cs2 lacks comes to SAPI in its ASCII form). The USB COM port and raw stay byte for byte.
//
// XMODEM (2026-10-28, xmodem=1; off without the key, as a real card; USB and TCP sides, binary or UTF-8). A transfer is recognized by a packet
// header (SOH or STX, the block number n, FFh - n: XMODEM, XMODEM-1K, YMODEM) in either direction, or by a NAK that
// SAPI sends (a receiver asking). Meanwhile the conversion is off (it changes the bytes 80h and up), and the PC gets
// only the protocol: when SAPI sends, whole packets, EOT and CAN; when SAPI receives, ACK, NAK and CAN. The text that
// a CP/M program prints between them on the same line (DOPC10 "Vysilam paket NN", DOCPM10 "Cekam paket #NN") is
// dropped: a terminal program takes it for noise and empties its buffer, the packet behind it too (Tera Term, seen
// 2026-10-28), and the C of "Cekam" for a request of CRC. On a real line at 9600 Bd these came apart in time; over TCP
// they come in one piece. The transfer ends with the ACK of EOT, a CAN, after SERLINE_XM_QUIET_MS without a byte, or when a
// NAK of SAPI is not followed by a packet within SERLINE_XM_CONFIRM_MS. To see a header the first two bytes of one are
// held a moment (hold_ms: three characters of the line), a Ctrl-A or Ctrl-B typed alone goes on after that.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "tcpser.h"

// an XMODEM packet passing after its header: data bytes left, their checksum and CRC-16, the check bytes (chk 1: the
// first, 2: the second of CRC); its end is told by the check that fits, not by what the receiver asked for
typedef struct {
    uint16_t data, crc;
    uint8_t sum, chk;
} serline_pkt_t;

typedef struct {
    bool usb;                           // the second USB COM port
    tcpser_t *tcp;                      // a TCP server, NULL = none
    uint16_t tcp_port;
    bool telnet;
    bool utf8;                          // charset=utf-8: KOI-8cs2 <-> UTF-8 on the telnet side
    bool xm_auto;                       // xmodem=1: XMODEM recognized (above)
    uint8_t xm;                         // a transfer now: 0 none, 1 SAPI sends, 2 SAPI receives
    bool xm_confirmed;                  // ... a packet came (else a NAK of SAPI alone started it)
    bool eot;                           // the sender gave EOT: the next ACK ends the transfer
    bool pc_crc, sapi_crc;              // the receiver asked for CRC ('C', else NAK): the length of a packet
    uint32_t xm_ms, xm_since;           // the last byte of the transfer either way, its start
    serline_pkt_t po, pi;               // the packet passing (SAPI sends / the PC sends)
    uint8_t ph[3], ph_n;                // the last bytes from the PC, for a header
    uint32_t n_bin, n_dropped;          // transfers seen, bytes of text dropped
    uint16_t hold_ms;                   // how long the start of a possible header is held (0: SERLINE_XM_HOLD_MS)
    uint8_t rd[3], rd_n;                // from the terminal: bytes looked at, not given to SAPI yet
    uint32_t rd_ms;
    uint8_t wr[3], wr_n;                // to the terminal: the start of a possible header, held
    uint32_t wr_ms;
    uint8_t in[4], in_n, in_need;       // a UTF-8 character from the terminal, being collected
    uint8_t out[8], out_n, out_i;       // its KOI-8cs2 bytes for SAPI
    char label[24];                     // "DSM-1 line A, 10h"
} serline_t;

// The DPI.INI value: usb | telnet:<port> | raw:<port> | none, or usb with one TCP side ("usb,telnet:2323").
// Opens what it can; a config_problem for what not (the USB port taken, a TCP port used twice, a wrong value).
void serline_open(serline_t *l, const char *section, const char *key, const char *value, const char *label);
// charset=<value> of the line: utf-8 (koi8, none, binary or no key: as it is); after serline_open
void serline_charset(serline_t *l, const char *section, const char *key, const char *value);
#define SERLINE_XM_QUIET_MS 6000u     // over the 4 s of a retry of DOPC10/DOCPM10
#define SERLINE_XM_CONFIRM_MS 10000u
#define SERLINE_XM_HOLD_MS 30u
// xmodem=<value>: 1 or 0 (no key: 0); after serline_open
void serline_xmodem(serline_t *l, const char *section, const char *key, const char *value);
void serline_set_hold_ms(serline_t *l, uint32_t ms);  // three characters of the line (its speed)
// At once, from the console or the web (2026-10-28). NULL, or why not (UTF-8 only on a telnet side).
const char *serline_set_charset(serline_t *l, bool utf8);
void serline_set_xmodem(serline_t *l, bool on);
bool serline_can_convert(const serline_t *l);           // has a telnet side
bool serline_utf8(const serline_t *l);                  // charset=utf-8 there
bool serline_binary(const serline_t *l);                // an XMODEM transfer now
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
