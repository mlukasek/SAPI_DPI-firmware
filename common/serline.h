// The PC side of an emulated serial line (DSM-1, DSP-1; 2026-10-17): the second USB COM port, a TCP server (telnet
// or raw), or both at once. With both, what the card sends goes to each side, what comes from either is taken,
// and a terminal is there (DCD, CTS) when one of them is connected: with the USB cable a terminal on the COM
// port, without it telnet over Wi-Fi, nothing to switch. 'lines' in the console shows who is on each line.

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
    char label[24];                     // "DSM-1 line A, 10h"
} serline_t;

// The DPI.INI value: usb | telnet:<port> | raw:<port> | none, or usb with one TCP side ("usb,telnet:2323").
// Opens what it can; a config_problem for what not (the USB port taken, a TCP port used twice, a wrong value).
void serline_open(serline_t *l, const char *section, const char *key, const char *value, const char *label);
bool serline_connected(serline_t *l);
void serline_write(serline_t *l, uint8_t b);
int serline_read(serline_t *l);                         // -1 = nothing
void serline_poll(serline_t *l);                        // main loop
void serline_side(serline_t *l, char *b, size_t n);     // "telnet 2324 (connected), USB COM port"
void serline_print_all(void);                           // console 'lines': one sh_line per line
