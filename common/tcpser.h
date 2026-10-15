// A serial line over TCP for emulated cards (step 19): a server on the DPI's Wi-Fi address with one client at a
// time. telnet: the client is told WILL ECHO and WILL SUPPRESS-GO-AHEAD (character mode, no local echo), IAC
// sequences are taken out, IAC IAC is 255, CR NUL is CR. raw: the bytes as they are. Core 0 (lwIP).

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct tcpser tcpser_t;

tcpser_t *tcpser_open(uint16_t port, bool telnet);     // NULL: no memory or no listen
int tcpser_read(tcpser_t *t);                           // -1 = nothing
bool tcpser_write(tcpser_t *t, uint8_t b);              // false = no room (or no client: dropped, true)
bool tcpser_connected(tcpser_t *t);
void tcpser_poll(tcpser_t *t);                          // main loop: push what was written
