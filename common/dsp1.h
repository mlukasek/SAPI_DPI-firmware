// DSP-1 two channel serial board of the SAPI-1 (Tesla Elstroj, 3WN 120 05), from SAPIemu src/cards/dsp1.cpp,
// src/chips/i8251.cpp and docs/desky/DSP-1.md. Two Intel 8251 (MHB8251) in the asynchronous mode:
//   ports  high digit of the base (switch SA2) and the low digits by SA1: channel 2 (connector X2) at X0/X1 or X8/X9,
//          channel 1 (X3) at X2/X3 or XA/XB, the interrupt mask at X4 or XC (write only). C/D = A0: data, control.
//          J. Biba (XMODEM programs DOPCP, DOCPMP): 48h, 4Ah, 4Ch.
//   rate   SA3 (channel 2) / SA4 (channel 1): N = 0..6, TxC = RxC = 153.6 kHz / 2^N (N = 6: 3.2 kHz); with the
//          x16 factor of the mode instruction N = 0 is 9600 Bd.
// The PC side of each channel as on DSM-1: the second USB serial port of the DPI or telnet / raw TCP over Wi-Fi.
// Characters take their time; a character from the PC comes only after the Z80 read the previous one (the board
// had RTS, J. Biba's programs raise it only while they wait). CTS (and DSR in the status) is the cable: always
// ready, or 'connected' = only while a terminal is there. The interrupt (INT0 through the mask) is not emulated.
//   [card.dsp]
//   type=DSP-1
//   high=4                     ; SA2: upper hex digit of the ports
//   ch2=X8                     ; X0, X8 or none (SA1)
//   ch1=XA                     ; X2, XA or none
//   mask=XC                    ; X4, XC or none
//   rate_x2=0                  ; N for channel 2 (SA3), rate_x3 for channel 1 (SA4)
//   backend_x2=telnet:2325     ; usb | telnet:port | raw:port | none; backend_x3 for channel 1
//   cts=1                      ; 1 = the cable says ready, connected = only while a terminal is there

#pragma once

#include <stdbool.h>
#include <stdint.h>

bool dsp1_init(void);
void dsp1_poll(void);                   // core 0: the lines
void dsp1_reset(void);                  // SAPI reset: both 8251s and the mask
void dsp1_print(void);
void dsp1_lines(uint8_t port[2], uint32_t baud[2]);    // for the web: X2 and X3, port 0 = none
// as dsm1_line_set / dsm1_line_state (lines set, the web): baud of SA3/SA4 (9600..200), charset, xmodem
const char *dsp1_line_set(uint8_t port, const char *what, const char *value);
void dsp1_line_state(uint8_t port, int *charset, bool *xmodem, bool *binary);
