// A serial line over TCP for emulated cards (step 19): a server on the DPI's Wi-Fi address with one client at a
// time; a new client takes the line from the old one (as a cable plugged in anew), TCP keepalive frees a dead one
// (2026-10-21). telnet: the client is told WILL ECHO and WILL SUPPRESS-GO-AHEAD (character mode, no local echo), IAC
// sequences are taken out, IAC IAC is 255, CR NUL and CR LF are CR (the Enter of a telnet client: PuTTY sends
// CR LF, and the LF reached CP/M as one more key, which stops DIR after its first line). raw: the bytes as they
// are. Core 0 (lwIP).

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct tcpser tcpser_t;

tcpser_t *tcpser_open(uint16_t port, bool telnet);     // NULL: no memory or no listen
int tcpser_read(tcpser_t *t);                           // -1 = nothing
bool tcpser_write(tcpser_t *t, uint8_t b);              // false = no room (or no client: dropped, true)
bool tcpser_connected(tcpser_t *t);
void tcpser_poll(tcpser_t *t);                          // main loop: push what was written
const char *tcpser_peer(tcpser_t *t);                   // the client's IP address ("" = none)
uint32_t tcpser_since(tcpser_t *t);                     // ms since boot when the client came
uint32_t tcpser_clients(tcpser_t *t);                   // clients so far: a new one may take the line from the old
