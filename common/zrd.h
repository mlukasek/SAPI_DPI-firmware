// ZRD-1V / ZRMD-1 RAM disk: tracking what the Z80 does with it, and reading it as bus master
//
// Registers (SAPIemu docs/desky/ZRMD-1.md, base 60h):
//   60h  data, read and write; the low address byte (61h) counts up after every access,
//        only inside a 256-byte page (no carry into 62h)
//   61h  A0-A7 (write only; a read returns FFh and loads FFh), 62h A8-A15, 63h A16-A21 in bits 0-5
//   63h  bits 6/7 are also MAP1/MAP2 of RAM-1V (and of ZRMD-1): writing 63h changes the memory map!
//   /RES clears nothing on ZRD-1V rev 1.1 (measured in SAPIemu).

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "sniffer.h"

#define ZRD_SIZE (4u * 1024u * 1024u)

typedef struct {
    bool known61, known62, known63;     // the Z80 has written the register since the Pico started
    uint8_t r61, r62, r63;              // last values written by the Z80
    uint8_t n60;                        // accesses to 60h since the last write to 61h (mod 256)
    uint32_t accesses;                  // all Z80 accesses to 60h-63h seen
    uint32_t last_access_us;            // time_us_32() of the last one (valid if accesses > 0)
} zrd_shadow_t;

// The first port of the card (60h; ZRD-1V can be moved by its jumpers in steps of 4). Before any session.
void zrd_set_base(uint8_t base);
uint8_t zrd_base(void);

// Feed every captured I/O cycle of the Z80 here: zrd_track from the sniffer callback (interrupt context), or
// zrd_track_pins with the cycle word from the devio cycle hook (core 1).
void zrd_track(const io_cycle_t *c);
void zrd_track_pins(uint32_t pins);

zrd_shadow_t zrd_shadow(void);

// Read len bytes from RAM disk address addr (0 .. 4 MB) into buf, in bus master sessions of 512 B (~0.6 ms each,
// the Z80 runs 300 us between them).
// Refuses unless SAPI runs and the Z80 has not touched 60h-63h for idle_ms milliseconds.
// Afterwards 61h-63h are restored to what the Z80 left there (MAP1/MAP2 in 63h are always preserved).
// Returns NULL or an error text.
const char *zrd_read(uint32_t addr, uint8_t *buf, uint32_t len, uint32_t idle_ms);
// ... or this (the same pointer), before a session while a serial card of the rack receives (bm_uart_is_quiet): try
// again later, the part read so far is to be read again
extern const char ZRD_UART_BUSY[];

// Write len bytes from buf to RAM disk address addr, the same way (one session, same checks and restore).
// ZRD-1V rev 1.1 (the author's card) has no write lock. Rev 2.1 accepts writes only in a 20 ms window after
// an access to 62h - each page here starts with a write to 62h, so that window is always open.
// The caller should read the data back to verify (zrd_read).
const char *zrd_write(uint32_t addr, const uint8_t *buf, uint32_t len, uint32_t idle_ms);
