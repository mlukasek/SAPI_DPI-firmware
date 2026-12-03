// Are the physical cards of DPI.INI [bench] in the rack? (benchcheck.h)
//
// Measured 2026-10-18 on the DPI-1L (bus in <port> <charge>): an empty port reads back exactly the charge (00, FF, 55,
// AA), DSM-1V 11h/15h read 7Fh and the RTC 72421 of the ZRMD-1 F_h whatever the charge. The ports of JPR-1V
// (01h-03h) do not answer a bus master: they serve its own Z80 only. Only registers without side effects are read
// (SAPIemu docs/desky): never the data of a UART (clears the received character), 42h of RMD-1 (every read moves
// its 16-bit address), the counters of an 8253 (the byte order flips), port A of an 8255 in mode 1 or 2. The data
// port of a RAM disk (60h of ZRD-1V / ZRMD-1) moves the low byte of its address: it is read 256 times, which leaves
// the address as it was (read_ramdisk; emulated cards since 2026-10-26, the cards of [bench] since 2026-12-03).

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "board.h"
#include "bm.h"
#include "cards.h"
#include "dpi_bus.h"
#include "shell.h"
#include "benchcheck.h"
#include "config.h"
#include "devio.h"
#include "ramdisk.h"
#include "warm.h"

#define MAX_CARDS 16
#define MAX_READS 16

typedef enum { R_NONE, R_OK, R_MISSING, R_CANNOT, R_ERROR } result_t;
typedef enum {
    K_UNKNOWN, K_CPU, K_MEM, K_DSM, K_MPH, K_ZRMD, K_RTC1, K_DSP, K_8255, K_RPD, K_RAMDISK, K_NOREAD
} kind_t;

typedef struct {
    uint8_t port, a, b;                 // read with D0-D7 charged to 00h (a) and to FFh (b)
} rd_t;

// The only static RAM of the check (~1.3 KB): the DPI-1 has a small heap, and FatFs takes its long name buffers from
// it (2026-10-19: with 4 KB of arrays here the heap kept 984 B, SECRET.INI could not be opened at the start and Wi-Fi
// stayed off). The work arrays are on the stack of core 0 (6 KB, ~1.6 KB used).
static struct {
    char name[18];
    uint8_t r;                          // result_t
    char text[64];
} res[MAX_CARDS];
static int n_res;
static uint32_t checked_ms;             // 0 = never
static bool pending = true;             // the first check after the start
static uint32_t running_since;
static bool busy_retry;                 // a memory check met the Z80 on the RAM disk (63h is shared): again in 1 s
static uint32_t retry_at;
static bool retry_armed;                // retry_at counts (plan 12.3: a stale one 25 days back read as the future)
static int retries;
static char emu_text[96];               // the emulated cards against the rack: "" = not checked
static bool emu_pending = true;         // that check soon after SAPI runs (before the BIOS looks at its cards)
static bool in_poll;                    // bench_check_poll runs it (not the console)
static bool gate_ok;                    // DPI-1L: the start gate got /HLDA since the DPI started (JP1/JP2 in BM)
static bool gated;                      // the gate checked the cards before SAPI counted as running (200 ms)
static uint32_t off_since;              // ms when SAPI stopped counting as running, 0 = it runs

void bench_check_request(void) {
    pending = true;
    retry_armed = false;
}

static kind_t kind_of(const char *name) {
    static const struct {
        const char *prefix;
        kind_t k;
    } t[] = {
        {"JPR-", K_CPU}, {"RAM-", K_MEM}, {"AND-", K_MEM}, {"CGA-", K_MEM}, {"ROM-", K_MEM}, {"DSM-1", K_DSM},
        {"MPH-1", K_MPH}, {"ZRMD-1", K_ZRMD}, {"RTC-1", K_RTC1}, {"DSP-1", K_DSP}, {"IDE-1", K_8255},
        {"DPP-1", K_8255}, {"RPD-1", K_RPD}, {"ZRD-1", K_RAMDISK}, {"RMD-1", K_NOREAD},
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        if (!strncasecmp(name, t[i].prefix, strlen(t[i].prefix))) return t[i].k;
    }
    return K_UNKNOWN;
}

// "60-63h, 70-7Fh" -> {60,63}, {70,7F}
static int ranges(const char *s, uint8_t lo[], uint8_t hi[], int max) {
    int n = 0;
    while (*s && n < max) {
        char *e;
        unsigned long a = strtoul(s, &e, 16), b = a;
        if (e == s) {
            s++;
            continue;
        }
        if (*e == '-') b = strtoul(e + 1, &e, 16);
        if (a <= 0xFF && b <= 0xFF && b >= a) {
            lo[n] = (uint8_t)a;
            hi[n] = (uint8_t)b;
            n++;
        }
        s = e;
    }
    return n;
}

// the ports to read for one card: base and offsets by its kind; 0 ports when it cannot be checked
static int plan(kind_t k, const uint8_t lo[], const uint8_t hi[], int nr, uint8_t ports[]) {
    if (!nr) return 0;
    uint8_t b = lo[0];
    int n = 0;
    switch (k) {
    case K_DSM:                         // 6402 status +1 (b5-b0 always 1); channel B +5 when the card has it
        ports[n++] = (uint8_t)(b + 1);
        if (hi[0] >= b + 5) ports[n++] = (uint8_t)(b + 5);
        break;
    case K_MPH:                         // STATUS +3: D2 and D1 wired to 0
        ports[n++] = (uint8_t)(b + 3);
        break;
    case K_ZRMD:                        // the RTC 72421: the range of 16 ports (70h-7Fh)
        for (int i = 0; i < nr; i++) {
            if (hi[i] - lo[i] == 15) {
                for (int r = 0; r < 16; r++) ports[n++] = (uint8_t)(lo[i] + r);
                break;
            }
        }
        break;
    case K_RTC1:                        // 8255 port C +2
        ports[n++] = (uint8_t)(b + 2);
        break;
    case K_DSP:                         // 8251 status of both channels, +1 and +3
        ports[n++] = (uint8_t)(b + 1);
        ports[n++] = (uint8_t)(b + 3);
        break;
    case K_8255:                        // IDE-1, DPP-1: port C of both 8255s, +2 and +6
        ports[n++] = (uint8_t)(b + 2);
        if (hi[0] >= b + 6) ports[n++] = (uint8_t)(b + 6);
        break;
    case K_RPD:                         // status 25h: D1-D0 always 0
        ports[n++] = (uint8_t)(b + 5);
        break;
    case K_RAMDISK:                     // ZRD-1V (a ZRMD-1 without its clock range too): the data port, 256 reads
        ports[n++] = b;
        break;
    default:
        break;
    }
    return n;
}

// the bits the card drives (the same with both charges) and their value
static uint8_t drv(const rd_t *r) {
    return (uint8_t)~(r->a ^ r->b);
}

static bool sig(const rd_t *r, uint8_t mask, uint8_t want) {
    return (drv(r) & mask) == mask && (r->a & mask) == want;
}

static void set(int i, result_t r, const char *fmt, ...) {
    res[i].r = r;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(res[i].text, sizeof(res[i].text), fmt, ap);
    va_end(ap);
}

static void judge(int i, kind_t k, const rd_t *rd, int n) {
    switch (k) {
    case K_DSM: {
        bool a = sig(&rd[0], 0x3F, 0x3F), b = n > 1 && sig(&rd[1], 0x3F, 0x3F);
        if (!a) set(i, R_MISSING, "%02Xh (6402 status) does not answer", rd[0].port);
        else if (n > 1) set(i, R_OK, "6402 status %02Xh: %02X, %02Xh: %s", rd[0].port, rd[0].a, rd[1].port,
                            b ? "answers" : "no answer (channel B missing?)");
        else set(i, R_OK, "6402 status %02Xh: %02X", rd[0].port, rd[0].a);
        break;
    }
    case K_MPH:
        if (sig(&rd[0], 0x06, 0x00)) set(i, R_OK, "STATUS %02Xh: %02X", rd[0].port, rd[0].a);
        else set(i, R_MISSING, "%02Xh (STATUS) does not answer", rd[0].port);
        break;
    case K_ZRMD: {
        bool all = true;
        uint8_t d[16];
        for (int r = 0; r < 16; r++) {
            d[r] = rd[r].a & 0x0F;
            if (r < 13 && !sig(&rd[r], 0xF0, 0xF0)) all = false;
        }
        if (!all) {
            set(i, R_MISSING, "the RTC 72421 at %02Xh does not answer (the RAM disk is not read)", rd[0].port);
            break;
        }
        static const uint8_t top[13] = {9, 5, 9, 5, 9, 2, 9, 3, 9, 1, 9, 9, 6};
        bool valid = true;
        for (int r = 0; r < 13; r++) valid &= (r == 5 ? (d[5] & 3) : d[r]) <= top[r];
        set(i, R_OK, "RTC 72421 %02Xh: 20%u%u-%u%u-%u%u %u%u:%u%u:%u%u%s%s%s", rd[0].port, d[11], d[10], d[9], d[8], d[7],
            d[6], d[5] & 3, d[4], d[3], d[2], d[1], d[0], d[15] & 2 ? ", STOP" : "", d[15] & 8 ? ", TEST" : "",
            valid ? "" : ", not set");
        break;
    }
    case K_RTC1:
    case K_DSP:
    case K_8255: {
        int ok = 0;
        for (int r = 0; r < n; r++) ok += drv(&rd[r]) == 0xFF;
        if (ok == n) set(i, R_OK, "%02Xh answers: %02X%s", rd[0].port, rd[0].a, n > 1 ? ", the second chip too" : "");
        else if (ok) set(i, R_OK, "%d of %d chips answer", ok, n);
        else set(i, R_MISSING, "%02Xh does not answer", rd[0].port);
        break;
    }
    case K_RPD:
        if (sig(&rd[0], 0x03, 0x00)) set(i, R_OK, "status %02Xh: %02X", rd[0].port, rd[0].a);
        else set(i, R_MISSING, "%02Xh (status) does not answer", rd[0].port);
        break;
    default:
        break;
    }
}

#if defined(DPI_BOARD_DPI1)
// firmware/sapimem.c: memory reads with the bus charged, MAP1/MAP2 switched for the moment (63h of the Z80 kept)
const char *sapimem_probe(uint8_t map, uint16_t addr, uint16_t step, uint32_t n, bool slow, uint8_t *a, uint8_t *b,
                          uint8_t *seen);

// Memory cards (DPI-1): bytes spread over their range read with the bus charged to 00h and FFh (measured 2026-10-18:
// an empty range reads the charge back even with the slow strobe, RAM-1V, AND-1V and CGA-1V drive every bit). The
// map of the author's rack (mereni.md): RAM-1V 0000h-BFFFh always, AND-1V F800h with MAP1 = L, CGA-1V C000h with
// MAP1 = MAP2 = H. The graphics cards answer in their own windows: the slow strobe.
static void mem_check(int j, const char *name) {
    static const struct {
        const char *prefix;
        uint8_t map;                    // FFh: as the Z80 has it
        uint16_t addr, step;
        uint8_t n;
        bool slow;
        const char *where;
    } t[] = {
        {"RAM-", 0xFF, 0x0000, 0x1000, 12, false, "0000h-BFFFh"},
        {"AND-", 0x00, 0xF800, 0x0080, 16, true, "F800h-FFFFh (MAP1 = L)"},
        {"CGA-", 0xC0, 0xC000, 0x0400, 16, true, "C000h-FFFFh (MAP1 = MAP2 = H)"},
    };
    size_t i;
    for (i = 0; i < sizeof(t) / sizeof(t[0]) && strncasecmp(name, t[i].prefix, strlen(t[i].prefix)); i++) {}
    if (i == sizeof(t) / sizeof(t[0])) {
        set(j, R_CANNOT, "a memory card, where it answers is not known");
        return;
    }
    uint8_t a[16], b[16], seen = 0;
    const char *err = sapimem_probe(t[i].map, t[i].addr, t[i].step, t[i].n, t[i].slow, a, b, &seen);
    if (err && strstr(err, "using")) {
        busy_retry = true;
        set(j, R_CANNOT, "the Z80 uses the RAM disk (63h), again in a second");
        return;
    }
    if (err) {
        set(j, R_ERROR, "bus master: %s", err);
        return;
    }
    int ok = 0;
    for (int k = 0; k < t[i].n; k++) ok += a[k] == b[k];
    if (ok == t[i].n) set(j, R_OK, "%d of %d bytes in %s answer", ok, t[i].n, t[i].where);
    else if (!ok) set(j, R_MISSING, "nothing answers in %s", t[i].where);
    else set(j, R_MISSING, "only %d of %d bytes in %s answer", ok, t[i].n, t[i].where);
}
#endif

// The data port of a RAM disk (ZRD-1V, ZRMD-1) moves the low byte of its address at every read: 256 reads, as the
// counter of 61h wraps at 256 without a carry into 62h on both cards (SAPIemu docs/desky/ZRMD-1.md), end where the
// Z80 had it, whatever it was (/RES does not clear it, and the check can come in the middle of a sector). By turns
// charged to 00h and FFh: the first byte that is not the charge, for each (a stays 00h, b FFh: nothing answered).
// ~400 us (mereni.md 2026-10-26), within one bus master session. Nothing is written: 62h (the lock of ZRD-1V rev 2.1)
// and 63h (MAP1, MAP2) are not touched.
static void read_ramdisk(rd_t *d) {
    d->a = 0x00;
    d->b = 0xFF;
    for (int i = 0; i < 256; i++) {
        uint8_t q = i & 1 ? 0xFF : 0x00, v = bm_in_charged(d->port, q);
        if (!q && v != q && d->a == 0x00) d->a = v;
        if (q && v != q && d->b == 0xFF) d->b = v;
    }
}

// the ports of one card, each with the bus charged to 00h and FFh (a RAM disk: read_ramdisk), in one short bus
// master session
static const char *read_ports(rd_t *rd, int n, bool ramdisk) {
    if (!dpi_bus_sapi_running()) return "SAPI is off";
#if !defined(DPI_BOARD_DPI1)
    // as emu_check: with JP1/JP2 in INT a session pulls /INT0 and takes /INTA for /HLDA (stage 2 review)
    if (in_poll && !gate_ok) return "no start gate since the DPI started ('bench check')";
#endif
    const char *err = bm_begin_retry(2000);     // 2026-10-19: once "no /HLDA" in a night (a Repository WAIT)
    if (err) return err;
    for (int r = 0; r < n; r++) {
        if (bm_port_emulated(rd[r].port)) continue;     // the DPI itself: not read
        if (ramdisk) {
            read_ramdisk(&rd[r]);
            continue;
        }
        rd[r].a = bm_in_charged(rd[r].port, 0x00);
        rd[r].b = bm_in_charged(rd[r].port, 0xFF);
    }
    return bm_end();
}

// The RAM disks of [bench] (ZRD-1V, a ZRMD-1 listed without its clock): their data port is read only where the Z80
// has not run yet, in the start gate (SAPI switched on, a cold start), or when somebody asks ('bench check', Check
// now on the web, bench add). The check by itself (2 s after a reset or a start of the DPI) takes the last reading.
// The 256 reads leave the address as it was (measured 2026-10-26 and 2026-12-03), but before the Z80 runs even a
// card that did not wrap could do no harm: the BIOS sets the address before every sector (Martin, 2026-12-03). A card
// cannot leave the rack while SAPI runs: a reading counts until SAPI is off or in reset for 500 ms
// (bench_check_poll), and over a restart of the DPI (the warm state).
#define RD_SEEN 4
enum { RD_NONE, RD_GATE, RD_ASKED };
typedef struct {
    uint8_t port, a, b, how;            // how: RD_GATE, RD_ASKED; RD_NONE = a free entry
} rd_seen_t;
static rd_seen_t rd_seen[RD_SEEN];

static void rd_put(const rd_t *d, uint8_t how) {
    int i = 0;
    for (int k = RD_SEEN - 1; k >= 0; k--) {    // the entry of the port, else a free one, else the first
        if (rd_seen[k].how && rd_seen[k].port == d->port) {
            i = k;
            break;
        }
        if (!rd_seen[k].how) i = k;
    }
    rd_seen[i] = (rd_seen_t){d->port, d->a, d->b, how};
}

static const rd_seen_t *rd_get(uint8_t port) {
    for (int k = 0; k < RD_SEEN; k++) {
        if (rd_seen[k].how && rd_seen[k].port == port) return &rd_seen[k];
    }
    return NULL;
}

// any byte of the RAM differs from one of the charges at least
static void judge_ramdisk(int i, const rd_t *d, const char *how) {
    if (d->a != 0x00 || d->b != 0xFF) set(i, R_OK, "data %02Xh answers (%s)", d->port, how);
    else set(i, R_MISSING, "data %02Xh does not answer (%s)", d->port, how);
}

// a RAM disk of [bench]: read when asked, else the reading of the gate or of the last check
static void ramdisk_check(int j, uint8_t port) {
    if (bm_port_emulated(port)) {
        set(j, R_CANNOT, "the DPI emulates %02Xh itself", port);
        return;
    }
    rd_t d = {port, 0, 0};
    if (!in_poll) {
        const char *err = read_ports(&d, 1, true);
        if (err) {
            set(j, R_ERROR, "bus master: %s", err);
            return;
        }
        rd_put(&d, RD_ASKED);
        judge_ramdisk(j, &d, "256 reads, the address as it was");
        return;
    }
    const rd_seen_t *s = rd_get(port);
    if (!s) {
        set(j, R_CANNOT, "not read while the Z80 runs: 'bench check' or Check now");
        return;
    }
    d.a = s->a;
    d.b = s->b;
    judge_ramdisk(j, &d, s->how == RD_GATE ? "read in the start gate" : "read by the last 'bench check'");
}

// the kind of a [bench] card and the ports to read, from the readable ranges ('ports', key 0) of all its entries
static kind_t card_plan(const bench_card_t *c, int n, const char *name, uint8_t ports[], int *np) {
    kind_t kind = kind_of(name);
    uint8_t lo[8], hi[8];
    int nr = 0;
    for (int k = 0; k < n; k++) {
        if (c[k].key == 0 && !strcasecmp(c[k].name, name)) nr += ranges(c[k].ports, lo + nr, hi + nr, 8 - nr);
    }
    *np = plan(kind, lo, hi, nr, ports);
    if (kind == K_ZRMD && !*np && nr) {     // a ZRMD-1 listed without its clock (70h-7Fh): its RAM disk
        kind = K_RAMDISK;
        *np = plan(kind, lo, hi, nr, ports);
    }
    return kind;
}

// the data ports of the RAM disks of [bench], for the gate (DPI.INI: before its bus master session)
static int bench_ramdisks(uint8_t out[], int max) {
    bench_card_t c[MAX_CARDS];          // on the stack, see res
    int n = cards_bench_read(c, MAX_CARDS), m = 0;
    for (int i = 0; i < n && m < max; i++) {
        bool seen = false;              // one per name ([bench] may list a card under 'ports' and 'write')
        for (int k = 0; k < i; k++) seen |= !strcasecmp(c[k].name, c[i].name);
        uint8_t ports[MAX_READS];
        int np = 0;
        if (!seen && card_plan(c, n, c[i].name, ports, &np) == K_RAMDISK && np) out[m++] = ports[0];
    }
    return m;
}

// Is a physical card on the ports of an emulated card (2026-10-24: a DSM-1V put into the rack for a while, not in
// [bench])? Both would drive D0-D7 on every read. The DPI reads its own ports by bus master: the DPI-1's state
// machine stands still then (dpi1_bus_lend), on the DPI-1L (since 2026-10-26) devio_quiet_reads takes the T_READ
// bits away meanwhile (its PIO would pull RDY for a core 1 that stands still). The registers of 'plan' (no side
// effects), for the floppy controllers the main status of the 8272 (base + 0); with the bus charged to 00h and FFh:
// an empty port reads the charge back. A card found there: the reads of the emulated card off (devio_mute; its
// writes stay, a RAM disk does not store its data writes: ramdisk_mute) and a problem on the web; at the next start
// of SAPI checked again, back when the physical card is out. Nothing goes into DPI.INI (2026-10-24: off in DPI.INI it
// stayed off with the DSM-1V out, and the BIOS took the floating bus at 10h for a terminal). A RAM disk (ZRD-1V,
// ZRMD-1) has only its data port to read and every read moves the low byte of its address (2026-10-26: the emulated
// ZRD-1V on 60h was not muted beside the ZRMD-1): read 256 times, as the counter of 61h wraps at 256 without a carry
// into 62h on both cards (SAPIemu docs/desky/ZRMD-1.md), it ends where the Z80 had it, whatever it was (/RES does not
// clear it, and the check can come in the middle of a sector): read_ramdisk.
// Two safeguards (plan 9f, the review of 2026-10-26): a wrongly muted card leaves a floating bus (the lesson of
// 2026-10-24), so the reads count only when a free port read its charge back in the same session, and a card counts
// as present only when a second round of reads says so too.
typedef struct {
    const char *name;
    uint8_t base;                       // the first port the card reads (a RAM disk: its data port)
    bool ramdisk;
    int np;
    rd_t rd[MAX_READS];
} emu_card_t;

typedef enum { EMU_ABSENT, EMU_PRESENT, EMU_UNSURE } emu_state_t;

// the emulated cards with ports to read
static int emu_cards(emu_card_t *e, int max) {
    const char *names[16];
    uint8_t first[16];
    int nc = devio_cards(names, first, 16), n = 0;
    for (int c = 0; c < nc && n < max; c++) {
        const char *name = names[c];
        uint8_t lo[8], hi[8], ports[MAX_READS];
        int nr = devio_card_reads(name, lo, hi, 8), np = 0;
        kind_t k = kind_of(name);
        if (strstr(name, "72421")) k = K_ZRMD;  // the clock: its 16 registers (no side effects)
        bool ramdisk = nr && !strncasecmp(name, "RAM disk", 8);    // ZRD-1V or ZRMD-1 (cards.c), "#2" too
        if (ramdisk) ports[np++] = lo[0];
        else if (k == K_DSM || k == K_8255 || k == K_RPD || k == K_DSP || k == K_RTC1 || k == K_ZRMD) {
            np = plan(k, lo, hi, nr, ports);
        }
        else if (nr && (!strncasecmp(name, "MFC-", 4) || !strncasecmp(name, "FDC-", 4))) ports[np++] = lo[0];
        if (!np) continue;
        e[n] = (emu_card_t){name, lo[0], ramdisk, np, {{0}}};
        for (int r = 0; r < np; r++) e[n].rd[r] = (rd_t){ports[r], 0, 0};
        n++;
    }
    return n;
}

// one round of reads of a card (in a session): the first port that is not its charge, -1 = none
static int emu_read(emu_card_t *e) {
    int hit = -1;
    for (int r = 0; r < e->np; r++) {   // not bm_port_emulated: the DPI does not answer itself (above)
        rd_t *d = &e->rd[r];
        if (e->ramdisk) {
            read_ramdisk(d);
        } else {
            d->a = bm_in_charged(d->port, 0x00);
            d->b = bm_in_charged(d->port, 0xFF);
        }
        if (hit < 0 && (d->a != 0x00 || d->b != 0xFF)) hit = r;
    }
    return hit;
}

// two rounds: present only when both find a port (the values of the first round are kept for the message)
static emu_state_t emu_judge(emu_card_t *e, int *hit) {
    *hit = emu_read(e);
    if (*hit < 0) return EMU_ABSENT;
    rd_t keep[MAX_READS];
    memcpy(keep, e->rd, sizeof(keep));
    int again = emu_read(e);
    memcpy(e->rd, keep, sizeof(keep));
    return again >= 0 ? EMU_PRESENT : EMU_UNSURE;
}

// a free port (no emulated card, nothing of [bench]; docs/porty.md: no known card uses D8h-DFh) reads its charge
// back, so the reads of this session mean something. No such port: true (nothing to compare with).
static bool emu_charge_ok(void) {
    static const uint8_t free_ports[] = {0xD8, 0xDC, 0xDA, 0xDE};
    int tried = 0;
    for (size_t i = 0; i < sizeof(free_ports) && tried < 3; i++) {
        uint8_t p = free_ports[i];
        if (devio_owner(p) || devio_bench_name(p)) continue;
        tried++;
        if (bm_in_charged(p, 0x00) == 0x00 && bm_in_charged(p, 0xFF) == 0xFF) return true;
    }
    return !tried;
}

// mute or unmute (memory only: also inside a session with the interrupts off); true when it changed
static bool emu_set(const emu_card_t *e, emu_state_t st) {
    if (st == EMU_PRESENT && !devio_muted(e->name)) {
        devio_mute(e->name, true);
        if (e->ramdisk) ramdisk_mute(e->base, true);    // its data writes are the physical card's
        return true;
    }
    if (st == EMU_ABSENT && devio_muted(e->name)) {
        devio_mute(e->name, false);
        if (e->ramdisk) ramdisk_mute(e->base, false);
        return true;
    }
    return false;
}

// the messages (after the session)
static void emu_report(const emu_card_t *e, emu_state_t st, int hit, bool changed) {
    char prefix[24];
    snprintf(prefix, sizeof(prefix), "%s muted:", e->name);
    if (st == EMU_ABSENT) {
        if (changed) {
            config_problem_drop(prefix);
            config_log("%s answers again: no physical card on its ports any more", e->name);
        }
        return;
    }
    if (st == EMU_UNSURE) {
        if (devio_muted(e->name)) {
            snprintf(emu_text, sizeof(emu_text), "%s muted (a physical card on %02Xh before; unsure this time)",
                     e->name, e->rd[hit].port);
        }
        config_log("%s: a physical card on %02Xh? the second round of reads said no (%02X / %02X), nothing changed",
                   e->name, e->rd[hit].port, e->rd[hit].a, e->rd[hit].b);
        return;
    }
    snprintf(emu_text, sizeof(emu_text), "%s muted: a physical card answers on %02Xh too (%02X / %02X)", e->name,
             e->rd[hit].port, e->rd[hit].a, e->rd[hit].b);
    if (changed) {
        config_problem("%s a physical card answers on %02Xh too (read %02X / %02X with the bus charged to 00 / "
                       "FF): the emulated card does not answer reads while it is there (checked at every start of "
                       "SAPI)", prefix, e->rd[hit].port, e->rd[hit].a, e->rd[hit].b);
    }
}

#define CHARGE_BAD "not checked: a free port did not read its charge back"

// one card after the other, each in its own short session (at a start of SAPI that the gate did not catch, and in
// 'bench check')
static void emu_check(void) {
    emu_card_t e[16];
    int n = emu_cards(e, 16);
    emu_pending = false;
#if !defined(DPI_BOARD_DPI1)
    // review 2026-10-26: with JP1/JP2 in INT a bus master session pulls /INT0 and takes /INTA for /HLDA: only after
    // the gate (the Z80 in DI after its reset) has shown the bus master, or by hand ('bench check')
    if (in_poll && !gate_ok) {
        snprintf(emu_text, sizeof(emu_text), "not checked: no start gate since the DPI started ('bench check')");
        return;
    }
#endif
    snprintf(emu_text, sizeof(emu_text), "no physical card on the ports of the emulated cards");
    if (!n) {
        snprintf(emu_text, sizeof(emu_text), "no emulated card with ports to check");
        return;
    }
    for (int c = 0; c < n; c++) {
        if (!dpi_bus_sapi_running()) return;
        const char *err = bm_begin_retry(2000);
        if (err) {
            snprintf(emu_text, sizeof(emu_text), "not checked (bus master: %s)", err);
            return;
        }
        devio_quiet_reads(true);
        bool ok = emu_charge_ok();
        int hit = -1;
        emu_state_t st = ok ? emu_judge(&e[c], &hit) : EMU_UNSURE;
        devio_quiet_reads(false);
        bool changed = ok && emu_set(&e[c], st);
        bm_end();
        if (!ok) {
            snprintf(emu_text, sizeof(emu_text), CHARGE_BAD);
            config_log("emulated cards " CHARGE_BAD ": nothing changed");
            return;
        }
        emu_report(&e[c], st, hit, changed);
    }
}

// The mutes over a restart of the DPI (stage 2, 2026-10-26): SAPI runs on, its rack does not change, but the mutes
// lived in devio only and the new start answered on those ports again. A record of the warm state (warm.h): the
// muted cards by name and first port, and gate_ok; back before devio_start, only muting, never unmuting, and only for
// the same card on the same port (review: a DPI.INI changed in between may put another card there); not at a cold
// start, nor what was saved while SAPI was off for long (the rack may have changed: the gate or emu_check decide).
#define WARM_CARDS 8
typedef struct {
    char name[20];
    uint8_t base;
} emu_warm_card_t;

typedef struct {
    emu_warm_card_t card[WARM_CARDS];
    uint8_t n, gate_ok;
    rd_seen_t rd[RD_SEEN];              // 2026-12-03: the readings of the RAM disks of [bench] (a new length: the
} emu_warm_t;                           // first restart after that firmware keeps nothing of this record)

static void emu_warm_save(void *buf) {
    emu_warm_t w;
    memset(&w, 0, sizeof(w));
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (!(off_since && now - off_since > 500u)) {
        emu_card_t e[16];
        int n = emu_cards(e, 16);
        for (int c = 0; c < n && w.n < WARM_CARDS; c++) {
            if (!devio_muted(e[c].name)) continue;
            snprintf(w.card[w.n].name, sizeof(w.card[0].name), "%s", e[c].name);
            w.card[w.n++].base = e[c].base;
        }
        w.gate_ok = gate_ok;
        memcpy(w.rd, rd_seen, sizeof(w.rd));
    }
    memcpy(buf, &w, sizeof(w));
}

static void emu_warm_restore(const void *buf) {
    if (board_cold_start()) return;
    emu_warm_t w;
    memcpy(&w, buf, sizeof(w));
    emu_card_t e[16];
    int n = emu_cards(e, 16);
    for (int i = 0; i < w.n && i < WARM_CARDS; i++) {
        for (int c = 0; c < n; c++) {
            if (strncmp(e[c].name, w.card[i].name, sizeof(w.card[0].name)) || e[c].base != w.card[i].base) continue;
            if (!emu_set(&e[c], EMU_PRESENT)) break;
            char prefix[24];
            snprintf(prefix, sizeof(prefix), "%s muted:", e[c].name);
            config_problem("%s a physical card answered on %02Xh before the restart of the DPI: still muted (checked "
                           "at every start of SAPI)", prefix, e[c].base);
            snprintf(emu_text, sizeof(emu_text), "%s muted (kept over the restart of the DPI)", e[c].name);
            break;
        }
    }
    gate_ok = w.gate_ok;
    memcpy(rd_seen, w.rd, sizeof(rd_seen));
}

void bench_check_warm(void) {
    warm_keep("emulated cards muted", sizeof(emu_warm_t), emu_warm_save, emu_warm_restore);
}

const char *bench_check_gate(void) {
    emu_card_t e[16];
    int n = emu_cards(e, 16), hit[16];
    emu_state_t st[16];
    bool changed[16];
    uint8_t rdp[RD_SEEN];
    int nrd = bench_ramdisks(rdp, RD_SEEN);
    memset(rd_seen, 0, sizeof(rd_seen));        // a new start: the rack may have changed
    gated = false;
    gate_ok = false;                    // every gate shows the jumpers again (stage 2 review)
    const char *err = bm_begin_from_wait();
    if (err) return err;                // refused before the WAIT: still held (the caller); else the Z80 runs
    gate_ok = true;
    devio_rdy_to_pio();                 // the Z80 is off the bus: RDY from the SIO to the PIO now (cold start)
    devio_quiet_reads(true);
    bool ok = emu_charge_ok();
    for (int c = 0; c < n; c++) st[c] = ok ? emu_judge(&e[c], &hit[c]) : EMU_UNSURE;
    devio_quiet_reads(false);
    for (int r = 0; ok && r < nrd; r++) {      // the RAM disks of [bench], before the Z80 ran (~400 us each)
        if (bm_port_emulated(rdp[r])) continue;
        rd_t d = {rdp[r], 0, 0};
        read_ramdisk(&d);
        rd_put(&d, RD_GATE);
    }
    for (int c = 0; c < n; c++) changed[c] = ok && emu_set(&e[c], st[c]);
#if defined(DPI_BOARD_DPI1)
    // the ECMON signature AA 55 00 at F792h (main.c ecmon_menu) in the same session: ECMON shows its menu
    uint8_t sig[3] = {0, 0, 0};
    if (dpi_config.ecmon_menu) {
        for (uint16_t a = 0xF792u; a < 0xF795u; a++) bm_mem_write(a, 0x00);
        for (int i = 0; i < 3; i++) sig[i] = bm_mem_read((uint16_t)(0xF792u + i));     // 2026-10-26: diagnostics
    }
#endif
    err = bm_end();
    gated = ok;                         // review 2026-10-26: not when nothing was checked
    uint32_t ms = to_ms_since_boot(get_absolute_time());
    off_since = ms ? ms : 1u;           // its 500 ms count from the gate, not from the power-off before
#if defined(DPI_BOARD_DPI1)
    if (dpi_config.ecmon_menu) {
        config_log("start gate: ECMON signature written 00 00 00 at F792h, read back %02X %02X %02X", sig[0], sig[1],
                   sig[2]);
    }
#endif
    emu_pending = false;
    snprintf(emu_text, sizeof(emu_text), n ? "no physical card on the ports of the emulated cards" :
             "no emulated card with ports to check");
    if (!ok) {
        snprintf(emu_text, sizeof(emu_text), CHARGE_BAD);
        return CHARGE_BAD;
    }
    for (int c = 0; c < n; c++) emu_report(&e[c], st[c], hit[c], changed[c]);
    return err;
}

void bench_check_run(void) {
    bench_card_t c[MAX_CARDS];          // on the stack, see res
    int n = cards_bench_read(c, MAX_CARDS);
    n_res = 0;
    // one entry per name ([bench] may list a card under 'ports' and 'write')
    for (int i = 0; i < n; i++) {
        int j;
        for (j = 0; j < n_res && strcasecmp(res[j].name, c[i].name); j++) {}
        if (j < n_res) continue;
        n_res++;
        snprintf(res[j].name, sizeof(res[j].name), "%s", c[i].name);
        res[j].r = R_NONE;
        res[j].text[0] = 0;
        uint8_t ports[MAX_READS];
        int np = 0;
        kind_t kind = card_plan(c, n, c[i].name, ports, &np);
        switch (kind) {
        case K_CPU:
            if (dpi_bus_sapi_running()) set(j, R_OK, "the processor card, SAPI runs");
            else set(j, R_CANNOT, "the processor card, SAPI is off");
            break;
        case K_MEM:
#if defined(DPI_BOARD_DPI1L)
            set(j, R_CANNOT, "a memory card, the DPI-1L sees only I/O");
#else
            mem_check(j, res[j].name);
#endif
            break;
        case K_RAMDISK:
            if (np) ramdisk_check(j, ports[0]);
            else set(j, R_CANNOT, "no readable port in [bench]");
            break;
        case K_NOREAD:                  // RMD-1: back only after 65536 reads
            set(j, R_CANNOT, "reading its ports changes it (RAM disk address)");
            break;
        case K_UNKNOWN:
            set(j, R_CANNOT, "an unknown card, what is safe to read is not known");
            break;
        default: {
            rd_t rd[MAX_READS];
            for (int r = 0; r < np; r++) rd[r] = (rd_t){ports[r], 0, 0};
            const char *err = np ? read_ports(rd, np, false) : NULL;
            if (!np) set(j, R_CANNOT, "no readable port in [bench]");
            else if (err) set(j, R_ERROR, "bus master: %s", err);
            else judge(j, kind, rd, np);
            break;
        }
        }
    }
    emu_check();
    uint32_t now = to_ms_since_boot(get_absolute_time());
    checked_ms = now ? now : 1u;         // 0 = never (not now | 1: that may be 1 ms ahead of the clock)
    pending = busy_retry && retries++ < 30;
    if (!pending) retries = 0;
    busy_retry = false;
    retry_at = now + 1000u;
    retry_armed = pending;
}

void bench_check_poll(void) {
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (!dpi_bus_sapi_running()) {
        running_since = 0;
        // not now | 1u: 1 ms ahead of now, now - off_since wrapped and cleared gate_ok at every second reset
        // (2026-10-27, DPI-1L)
        if (!off_since) off_since = now ? now : 1u;
        if (now - off_since > 500u) {   // off or in reset for long: a gate is old news, the jumpers may change
            gated = false;
            gate_ok = false;
            memset(rd_seen, 0, sizeof(rd_seen));    // and the rack (the RAM disks of [bench])
        }
        if (!gated) emu_pending = true; // SAPI off or reset: the rack may change, check the emulated cards again
        return;
    }
    off_since = 0;
    if (!running_since) {
        running_since = now ? now : 1u;
        gated = false;
    }
    in_poll = true;
    if (emu_pending && !dpi_bus_power_on_held()) emu_check();      // at once (SAPI runs stable for 200 ms already)
    if (pending && now - running_since > 2000u && (!retry_armed || (int32_t)(now - retry_at) >= 0)) bench_check_run();
    in_poll = false;
}

const char *bench_check_emulated(void) {
    return emu_text;
}

void bench_check_print(void) {
    if (!checked_ms) {
        sh_head("bench check", "not yet (after SAPI runs 2 s, or 'bench check')");
        return;
    }
    uint32_t s = (to_ms_since_boot(get_absolute_time()) - checked_ms) / 1000u;
    if (s < 120) sh_head("bench check", "%lu s ago (bus master, registers without side effects)", (unsigned long)s);
    else sh_head("bench check", "%lu min ago (bus master, registers without side effects)", (unsigned long)(s / 60));
    static const char *const word[] = {"", "ok", "missing", "cannot check", "error"};   // result_t
    for (int i = 0; i < n_res; i++) {
        const char *on = res[i].r == R_OK ? sh_green() : res[i].r == R_MISSING || res[i].r == R_ERROR ? sh_red() : "";
        sh_line(res[i].name, "%s%s%s: %s", on, word[res[i].r], on[0] ? sh_off() : "", res[i].text);
    }
    if (emu_text[0]) sh_line("emulated", "%s", emu_text);
}
