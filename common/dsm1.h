// DSM-1 (serial card with a cassette) and DSM-1V (two serial channels, no cassette), step 19. Registers as in
// SAPIemu (src/cards/dsm1.*, docs/desky/DSM-1.md, DSM-1V.md), the same as DMR-1:
//   +0 W modem control: b7 IER, b6 IET, b5 relay (DSM-1 recorder motor), b4 KAZ (DSM-1: UART on the cassette),
//        b3 RD, b2 BRK, b1 DTR, b0 RTS
//   +0 R modem status: b7 /CTS, b6 /DSR, b5 /DCD (0 = active: the PC side is connected), b4 RXD, b3 PE, b2 FE,
//        b1 OE, b0 INTR
//   +1 W UART control: b0 no parity, b1 2 stop bits, b3-2 word length, b4 even parity; R: b7 DR, b6 TBRE, b5-0 = 1
//   +2 data, +3 W UART reset (R FFh)
// Characters take their time at the configured baud rate (start, data, parity, stop bits), as on the real line.
// The PC side ("backend"): the second USB serial port of the DPI, or telnet / raw TCP over Wi-Fi (common/tcpser).
// DCD is active while a terminal has the USB port open or a TCP client is connected.
//   [card.dsm]
//   type=DSM-1                 ; or DSM-1V
//   base=18h                   ; channel A: 10h, 14h, 18h or 1Ch
//   baud=9600
//   backend=usb                ; usb | telnet:2323 | raw:2324 | none (telnet/raw: TCP over Wi-Fi, one client)
//   base_b=1Ch                 ; DSM-1V channel B (off without it), baud_b, backend_b
//   tape=/TAPE/TOOL80.DTP      ; DSM-1: the cassette in the recorder at start (common/tape.c), tape_wp=1
// A second card (2026-10-19): [card.dsm.2] with its own bases (the four channel bases are shared by both cards);
// the cassette stays with the first DSM-1.
// Not emulated: the interrupt (INT0; the software polls, the jumpers stay in BM) and the DSM-1V reset latch that
// waits for a memory read (the DPI does not see memory cycles).

#pragma once

#include <stdbool.h>
#include <stdint.h>

bool dsm1_init(const char *section, int n);     // card n of CARD_MAX ([card.dsm], [card.dsm.2])
void dsm1_poll(void);                   // main loop: characters on their time, the PC side
void dsm1_reset(void);                  // SAPI reset: modem control 0, UART reset
void dsm1_print(void);
bool dsm1_has_tape(void);              // a DSM-1 with the cassette (not DSM-1V)
uint8_t dsm1_tape_port(void);           // its base, 0 = none
int dsm1_lines(uint8_t port[4], uint32_t baud[4], uint8_t card[4]);    // for the web: all lines, the card of each
// a line set at once and saved in DPI.INI: baud <50-230400>, charset utf-8|binary, xmodem on|off; NULL or why not
const char *dsm1_line_set(uint8_t port, const char *what, const char *value);
// charset 0 = no telnet side (bytes as they are), 1 = binary, 2 = UTF-8; xmodem: recognized; binary: a transfer now
void dsm1_line_state(uint8_t port, int *charset, bool *xmodem, bool *binary);
const char *dsm1_card_name(int k);      // card k as configured: "DSM-1V", "DSM-1 #2" (NULL past the last)
void dsm1_tape_command(char *args);     // console 'tape ...' (DSM-1 only)
