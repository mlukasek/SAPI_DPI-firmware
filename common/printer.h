// The printer LST: of SAPI (2026-10-17), passively: ECMON prints through the JPR port P2 (OUT 03h a character,
// IN 03h the state: bit 7 = no printer, bit 6 = busy, strobe OUT 02h 1 then 3). The ports belong to the physical
// CPU card (JPR-1V: 3212 latches), the DPI only listens to what the Z80 writes there. Without a printer ECMON
// still writes every character to 03h, reads bit 7 and goes on, so nothing waits.
//
// Every print job (bytes until a pause) becomes a file /PRINT/LST-YYYYMMDD-HHMMSS.TXT, and the same bytes can go
// live to a PC (a serline: USB COM port, telnet, raw TCP for 'nc dpi 9100').
//   [printer]
//   port=03h              ; the port the Z80 writes the characters to; off = no capture (the default)
//   file=1                ; jobs into /PRINT on the SD card
//   pause=5               ; seconds without a character end the job
//   charset=utf-8         ; the file in UTF-8 (KOI-8cs2 converted), raw = the bytes as they came
//   line=raw:9100         ; live to the PC as well: usb | telnet:<port> | raw:<port> (serline.h), none

#pragma once

#include <stdbool.h>
#include <stdint.h>

void printer_init(void);                        // [printer] from DPI.INI
void printer_cycle(uint8_t port, uint8_t data); // core 1: a write cycle of the Z80
void printer_poll(void);                        // core 0 main loop: jobs into files, the live line
void printer_print(void);                       // console: state, jobs
void printer_set(int port);                     // console: -1 = off, else capture this port (until a restart)
void printer_sd_leaving(void);                  // the SD card goes to the PC: the job file is closed
