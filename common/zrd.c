// ZRD-1V / ZRMD-1 RAM disk: tracking what the Z80 does with it, and reading it as bus master
//
// Restoring the Z80's view after our session (rule BM 6 in navrh.md):
//   63h <- last value the Z80 wrote (A16-A21 and MAP1/MAP2); if never seen: 00h (A16-A21 = 0, MAP 00 = RAM,
//          what CP/M's boot loader writes too; the author: "MAP 0 0 is normally always RAM")
//   62h <- last value the Z80 wrote
//   61h <- last value the Z80 wrote + the number of 60h accesses since then (the counter position)
// Our own cycles are visible to the sniffer as well; they are flushed from its FIFO before the bus is
// given back, so the tracker never sees them.

#include "pico/stdlib.h"
#include "hardware/sync.h"
#include "dpi_bus.h"
#include "bm.h"
#include "zrd.h"

#define ZRD_DATA 0x60
#define ZRD_A0   0x61
#define ZRD_A8   0x62
#define ZRD_A16  0x63

static volatile zrd_shadow_t shadow;

void __not_in_flash_func(zrd_track)(const io_cycle_t *c) {
    if ((c->addr & 0xFCu) != ZRD_DATA) {
        return;
    }
    shadow.accesses++;
    shadow.last_access_us = c->t_us;
    switch (c->addr) {
        case ZRD_DATA:
            shadow.n60++;                       // read or write, the counter steps
            break;
        case ZRD_A0:
            // a write loads the counter; a read loads FFh (measured on ZRD-1V rev 1.1)
            shadow.r61 = (c->kind == 'W') ? c->data : 0xFF;
            shadow.known61 = true;
            shadow.n60 = 0;
            break;
        case ZRD_A8:
            shadow.r62 = (c->kind == 'W') ? c->data : 0xFF;
            shadow.known62 = true;
            break;
        case ZRD_A16:
            if (c->kind == 'W') {               // a read of 63h: ZRD-1V loads FFh into A16-A21 only (MAP latch
                shadow.r63 = c->data;           // on RAM-1V is write only); keep the MAP bits we know
            } else {
                shadow.r63 = (uint8_t)((shadow.r63 & 0xC0) | 0x3F);
            }
            shadow.known63 = true;
            break;
    }
}

zrd_shadow_t zrd_shadow(void) {
    uint32_t s = save_and_disable_interrupts();
    zrd_shadow_t copy = *(zrd_shadow_t *)&shadow;
    restore_interrupts(s);
    return copy;
}

// One bus master session: read (write = false) or write len bytes at RAM disk address addr.
static const char *__not_in_flash_func(zrd_session)(uint32_t addr, uint8_t *buf, uint32_t len, uint32_t idle_ms,
                                                     bool write) {
    if (addr >= ZRD_SIZE || len > ZRD_SIZE - addr) {
        return "address out of the 4 MB range";
    }
    if (!dpi_bus_sapi_running()) {
        return "SAPI is not running";
    }
    zrd_shadow_t sh = zrd_shadow();
    if (sh.accesses && (time_us_32() - sh.last_access_us) < idle_ms * 1000u) {
        return "the Z80 is using the RAM disk now, try later";
    }
    const char *err = bm_begin();       // from here on interrupts are off: the shadow cannot change
    if (err) {
        return err;
    }
    sh = zrd_shadow();
    const uint8_t map_bits = sh.known63 ? (sh.r63 & 0xC0) : 0x00;
    int last_bank = -1;

    while (len) {
        uint32_t page_left = 256u - (addr & 0xFFu);
        uint32_t n = len < page_left ? len : page_left;
        int bank = (int)((addr >> 16) & 0x3F);
        if (bank != last_bank) {
            bm_out(ZRD_A16, (uint8_t)(bank | map_bits));    // MAP1/MAP2 of RAM-1V unchanged
            last_bank = bank;
        }
        bm_out(ZRD_A8, (uint8_t)(addr >> 8));
        bm_out(ZRD_A0, (uint8_t)addr);
        if (write) {
            for (uint32_t i = 0; i < n; i++) {
                bm_out(ZRD_DATA, *buf++);           // the card writes the SRAM on the rising edge of /IOW
            }
        } else {
            for (uint32_t i = 0; i < n; i++) {
                *buf++ = bm_in(ZRD_DATA);
            }
        }
        addr += n;
        len -= n;
    }

    // give the Z80 its RAM disk back as it left it
    bm_out(ZRD_A16, sh.known63 ? sh.r63 : 0x00);
    bm_out(ZRD_A8, sh.known62 ? sh.r62 : 0x00);
    bm_out(ZRD_A0, sh.known61 ? (uint8_t)(sh.r61 + sh.n60) : 0x00);
    sniffer_flush();                    // our own cycles must not reach the tracker
    return bm_end();
}

const char *zrd_read(uint32_t addr, uint8_t *buf, uint32_t len, uint32_t idle_ms) {
    return zrd_session(addr, buf, len, idle_ms, false);
}

const char *zrd_write(uint32_t addr, const uint8_t *buf, uint32_t len, uint32_t idle_ms) {
    return zrd_session(addr, (uint8_t *)buf, len, idle_ms, true);   // buf is only read when writing
}
