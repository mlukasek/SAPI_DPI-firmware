// Are the physical cards of DPI.INI [bench] in the rack? (benchcheck.h)
//
// Measured 2026-10-18 on the DPI-1L (bus in <port> <charge>): an empty port reads back exactly the charge (00, FF, 55,
// AA), DSM-1V 11h/15h read 7Fh and the RTC 72421 of the ZRMD-1 F_h whatever the charge. The ports of JPR-1V
// (01h-03h) do not answer a bus master: they serve its own Z80 only. Only registers without side effects are read
// (SAPIemu docs/desky): never the data of a UART (clears the received character), 60h of a RAM disk (moves its
// address; only emu_check reads it, 256 times, which leaves the address as it was), 42h of RMD-1, the counters of an
// 8253 (the byte order flips), port A of an 8255 in mode 1 or 2.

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

#define MAX_CARDS 16
#define MAX_READS 16

typedef enum { R_NONE, R_OK, R_MISSING, R_CANNOT, R_ERROR } result_t;
typedef enum { K_UNKNOWN, K_CPU, K_MEM, K_DSM, K_MPH, K_ZRMD, K_RTC1, K_DSP, K_8255, K_RPD, K_NOREAD } kind_t;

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
static int retries;
static char emu_text[96];               // the emulated cards against the rack (DPI-1): "" = not checked
static bool emu_pending = true;         // that check soon after SAPI runs (before the BIOS looks at its cards)

void bench_check_request(void) {
    pending = true;
}

static kind_t kind_of(const char *name) {
    static const struct {
        const char *prefix;
        kind_t k;
    } t[] = {
        {"JPR-", K_CPU}, {"RAM-", K_MEM}, {"AND-", K_MEM}, {"CGA-", K_MEM}, {"ROM-", K_MEM}, {"DSM-1", K_DSM},
        {"MPH-1", K_MPH}, {"ZRMD-1", K_ZRMD}, {"RTC-1", K_RTC1}, {"DSP-1", K_DSP}, {"IDE-1", K_8255},
        {"DPP-1", K_8255}, {"RPD-1", K_RPD}, {"ZRD-1", K_NOREAD}, {"RMD-1", K_NOREAD},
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

// the ports of one card, each with the bus charged to 00h and FFh, in one short bus master session
static const char *read_ports(rd_t *rd, int n) {
    if (!dpi_bus_sapi_running()) return "SAPI is off";
    const char *err = bm_begin_retry(2000);     // 2026-10-19: once "no /HLDA" in a night (a Repository WAIT)
    if (err) return err;
    for (int r = 0; r < n; r++) {
        if (bm_port_emulated(rd[r].port)) continue;     // the DPI itself: not read
        rd[r].a = bm_in_charged(rd[r].port, 0x00);
        rd[r].b = bm_in_charged(rd[r].port, 0xFF);
    }
    return bm_end();
}

#if defined(DPI_BOARD_DPI1)
// Is a physical card on the ports of an emulated card (2026-10-24: a DSM-1V put into the rack for a while, not in
// [bench])? Both would drive D0-D7 on every read. The DPI-1 can read its own ports by bus master: the state machine
// stands still then (dpi1_bus_lend) and the emulation does not answer. The registers of 'plan' (no side effects),
// for the floppy controllers the main status of the 8272 (base + 0); with the bus charged to 00h and FFh: an empty
// port reads the charge back. A card found there: the reads of the emulated card off (devio_mute; its writes stay,
// a RAM disk does not store its data writes: ramdisk_mute)
// and a problem on the web; at the next start of SAPI checked again, back when the physical card is out. Nothing
// goes into DPI.INI (2026-10-24: off in DPI.INI it stayed off with the DSM-1V out, and the BIOS took the floating
// bus at 10h for a terminal). A RAM disk (ZRD-1V, ZRMD-1) has only its data port to read and every read moves the
// low byte of its address (2026-10-26: the emulated ZRD-1V on 60h was not muted beside the ZRMD-1): read 256 times,
// as the counter of 61h wraps at 256 without a carry into 62h on both cards (SAPIemu docs/desky/ZRMD-1.md), it ends
// where the Z80 had it, whatever it was (/RES does not clear it, and the check can come in the middle of a sector).
// Nothing is written: 62h (the lock of ZRD-1V rev 2.1) and 63h (MAP1, MAP2) are not touched.
static void emu_check(void) {
    const char *names[16];
    uint8_t first[16];
    int nc = devio_cards(names, first, 16), checked = 0, muted = 0;
    emu_pending = false;
    snprintf(emu_text, sizeof(emu_text), "no physical card on the ports of the emulated cards");
    for (int c = 0; c < nc; c++) {
        const char *name = names[c];
        uint8_t lo[8], hi[8], ports[MAX_READS];
        int nr = devio_card_reads(name, lo, hi, 8), np = 0;
        kind_t k = kind_of(name);
        if (strstr(name, "72421")) k = K_ZRMD;  // the clock: its 16 registers (no side effects)
        bool ramdisk = nr && !strncasecmp(name, "RAM disk", 8);    // ZRD-1V or ZRMD-1 (cards.c), "#2" too
        if (ramdisk) ports[np++] = lo[0];       // the data port (the base): the first port the card reads
        else if (k == K_DSM || k == K_8255 || k == K_RPD || k == K_DSP || k == K_RTC1 || k == K_ZRMD) {
            np = plan(k, lo, hi, nr, ports);
        }
        else if (nr && (!strncasecmp(name, "MFC-", 4) || !strncasecmp(name, "FDC-", 4))) ports[np++] = lo[0];
        if (!np) continue;
        rd_t rd[MAX_READS];
        for (int r = 0; r < np; r++) rd[r] = (rd_t){ports[r], 0, 0};
        if (!dpi_bus_sapi_running()) return;
        const char *err = bm_begin_retry(2000);
        if (err) {
            snprintf(emu_text, sizeof(emu_text), "not checked (bus master: %s)", err);
            return;
        }
        for (int r = 0; r < np; r++) {      // not bm_port_emulated: the DPI-1 does not answer itself (above)
            if (ramdisk) {                  // 256 reads (above), by turns charged to 00h and FFh: the first byte
                rd[r].a = 0x00;             // that is not the charge, for each
                rd[r].b = 0xFF;
                for (int i = 0; i < 256; i++) {
                    uint8_t q = i & 1 ? 0xFF : 0x00, v = bm_in_charged(rd[r].port, q);
                    if (!q && v != q && rd[r].a == 0x00) rd[r].a = v;
                    if (q && v != q && rd[r].b == 0xFF) rd[r].b = v;
                }
                continue;
            }
            rd[r].a = bm_in_charged(rd[r].port, 0x00);
            rd[r].b = bm_in_charged(rd[r].port, 0xFF);
        }
        bm_end();
        checked++;
        int hit = -1;
        for (int r = 0; r < np && hit < 0; r++) {
            if (rd[r].a != 0x00 || rd[r].b != 0xFF) hit = r;
        }
        char prefix[24];
        snprintf(prefix, sizeof(prefix), "%s muted:", name);
        if (hit < 0) {
            if (devio_muted(name)) {
                devio_mute(name, false);
                if (ramdisk) ramdisk_mute(lo[0], false);
                config_problem_drop(prefix);
                config_log("%s answers again: no physical card on its ports any more", name);
            }
            continue;
        }
        muted++;
        snprintf(emu_text, sizeof(emu_text), "%s muted: a physical card answers on %02Xh too (%02X / %02X)", name,
                 rd[hit].port, rd[hit].a, rd[hit].b);
        if (!devio_muted(name)) {
            devio_mute(name, true);
            if (ramdisk) ramdisk_mute(lo[0], true);     // its data writes are the physical card's
            config_problem("%s a physical card answers on %02Xh too (read %02X / %02X with the bus charged to 00 / "
                           "FF): the emulated card does not answer reads while it is there (checked at every start of "
                           "SAPI)", prefix, rd[hit].port, rd[hit].a, rd[hit].b);
        }
    }
    if (!checked) snprintf(emu_text, sizeof(emu_text), "no emulated card with ports to check");
    (void)muted;
}
#endif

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
        kind_t kind = kind_of(c[i].name);
        uint8_t lo[8], hi[8], ports[MAX_READS];
        int nr = 0;
        for (int k = 0; k < n; k++) {   // the readable ranges ('ports', key 0) of this name
            if (c[k].key == 0 && !strcasecmp(c[k].name, c[i].name)) nr += ranges(c[k].ports, lo + nr, hi + nr, 8 - nr);
        }
        int np = plan(kind, lo, hi, nr, ports);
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
        case K_NOREAD:
            set(j, R_CANNOT, "reading its ports changes it (RAM disk address)");
            break;
        case K_UNKNOWN:
            set(j, R_CANNOT, "an unknown card, what is safe to read is not known");
            break;
        default: {
            rd_t rd[MAX_READS];
            for (int r = 0; r < np; r++) rd[r] = (rd_t){ports[r], 0, 0};
            const char *err = np ? read_ports(rd, np) : NULL;
            if (!np) set(j, R_CANNOT, "no readable port in [bench]");
            else if (err) set(j, R_ERROR, "bus master: %s", err);
            else judge(j, kind, rd, np);
            break;
        }
        }
    }
#if defined(DPI_BOARD_DPI1)
    emu_check();
#endif
    uint32_t now = to_ms_since_boot(get_absolute_time());
    checked_ms = now ? now : 1u;         // 0 = never (not now | 1: that may be 1 ms ahead of the clock)
    pending = busy_retry && retries++ < 30;
    if (!pending) retries = 0;
    busy_retry = false;
    retry_at = now + 1000u;
}

void bench_check_poll(void) {
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (!dpi_bus_sapi_running()) {
        running_since = 0;
        emu_pending = true;             // SAPI off or reset: the rack may change, check the emulated cards again
        return;
    }
    if (!running_since) running_since = now ? now : 1u;
#if defined(DPI_BOARD_DPI1)
    if (emu_pending && !dpi_bus_power_on_held()) emu_check();      // at once (SAPI runs stable for 200 ms already)
#endif
    if (pending && now - running_since > 2000u && (int32_t)(now - retry_at) >= 0) bench_check_run();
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
