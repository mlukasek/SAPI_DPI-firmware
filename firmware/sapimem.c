// The memory of SAPI through the bus master of the DPI-1 (sapimem.h)

#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "ff.h"
#include "f_util.h"
#include "bm.h"
#include "dpi_bus.h"
#include "koi8.h"
#include "zrd.h"
#include "memwin.h"
#include "board.h"
#include "sapimem.h"
#include "debug.h"
#include "config.h"
#include "repo_fs.h"
#include "commands.h"

#if defined(DPI_BOARD_DPI1)          // memory cycles: U7/U8 of the DPI-1

#define PIECE      512                  // bytes per bus hold: ~0.4 ms write, as much to read back
#define SLOW_FROM  0xF800u              // AND-1V (in this SAPI on F800h, MAP1 = L): the slow strobe
#define SAY_ADDR   0xF800u              // the top line of the AND-1V
#define SAY_LEN    64
#define BLOCK      0xBF                 // semigraphics 2x3, all six on: a full block

// One piece within one bus hold: write (d != NULL) and read back into back
static const char *piece(uint16_t addr, const uint8_t *d, uint8_t *back, uint32_t n) {
    bool slow = (uint32_t)addr + n > SLOW_FROM;
    bm_init();
    const char *err = bm_begin_retry(2000);
    if (err) return err;
    bm_mem_slow(slow);
    if (d) {
        for (uint32_t i = 0; i < n; i++) bm_mem_write((uint16_t)(addr + i), d[i]);
    }
    for (uint32_t i = 0; i < n; i++) back[i] = bm_mem_read((uint16_t)(addr + i));
    bm_mem_slow(false);
    return bm_end();
}

const char *sapimem_write(uint16_t addr, const uint8_t *d, uint32_t n) {
    static uint8_t back[PIECE];
    static char msg[48];
    if ((uint32_t)addr + n > 0x10000u) return "beyond FFFFh";
    for (uint32_t done = 0; done < n;) {
        uint32_t k = n - done < PIECE ? n - done : PIECE;
        const char *err = piece((uint16_t)(addr + done), d + done, back, k);
        if (err) return err;
        for (uint32_t i = 0; i < k; i++) {
            if (back[i] != d[done + i]) {
                snprintf(msg, sizeof(msg), "%04lXh reads %02X, written %02X (ROM, no RAM?)",
                         (unsigned long)(addr + done + i), back[i], d[done + i]);
                return msg;
            }
        }
        done += k;
    }
    return NULL;
}

const char *sapimem_read(uint16_t addr, uint8_t *d, uint32_t n) {
    if ((uint32_t)addr + n > 0x10000u) return "beyond FFFFh";
    for (uint32_t done = 0; done < n;) {
        uint32_t k = n - done < PIECE ? n - done : PIECE;
        const char *err = piece((uint16_t)(addr + done), NULL, d + done, k);
        if (err) return err;
        done += k;
    }
    return NULL;
}

static int hexv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = (char)toupper((unsigned char)c);
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static bool ends_with(const char *s, const char *tail) {
    size_t a = strlen(s), b = strlen(tail);
    if (a < b) return false;
    for (size_t i = 0; i < b; i++) {
        if (toupper((unsigned char)s[a - b + i]) != tail[i]) return false;
    }
    return true;
}

static const char *load_hex(FIL *f, uint16_t *lo, uint32_t *hi, uint32_t *start) {
    static char line[600];
    static uint8_t rec[260];
    static char msg[48];
    uint32_t n_line = 0, entry = 0x10000u;
    while (f_gets(line, sizeof(line), f)) {
        n_line++;
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\r' || *p == '\n' || !*p) continue;
        if (*p++ != ':') goto bad;
        uint32_t n = 0;
        uint8_t sum = 0;
        while (hexv(p[0]) >= 0 && hexv(p[1]) >= 0 && n < sizeof(rec)) {
            rec[n] = (uint8_t)(hexv(p[0]) * 16 + hexv(p[1]));
            sum += rec[n++];
            p += 2;
        }
        if (n < 5 || n != 5u + rec[0] || sum) goto bad;
        uint16_t a = (uint16_t)(rec[1] << 8 | rec[2]);
        if (rec[3] == 0x00) {
            const char *err = sapimem_write(a, rec + 4, rec[0]);
            if (err) return err;
            if (a < *lo) *lo = a;
            if ((uint32_t)a + rec[0] > *hi) *hi = (uint32_t)a + rec[0];
        } else if (rec[3] == 0x01) {
            break;
        } else if (rec[3] == 0x03 && rec[0] == 4) {         // start segment address CS:IP: IP
            entry = (uint32_t)(rec[6] << 8 | rec[7]);
        } else if (rec[3] == 0x05 && rec[0] == 4) {         // start linear address
            entry = (uint32_t)(rec[6] << 8 | rec[7]);
        } else if ((rec[3] == 0x02 || rec[3] == 0x04) && (rec[4] | rec[5])) {
            snprintf(msg, sizeof(msg), "line %lu: an address over 64 KB", (unsigned long)n_line);
            return msg;
        }
        continue;
    bad:
        snprintf(msg, sizeof(msg), "line %lu: not an Intel HEX record", (unsigned long)n_line);
        return msg;
    }
    *start = entry < 0x10000u ? entry : *lo;
    return NULL;
}

const char *sapimem_load(const char *path, uint16_t addr, uint16_t *lo, uint32_t *hi, uint32_t *start) {
    static FIL f;
    static uint8_t buf[PIECE];
    *lo = 0xFFFFu;
    *hi = 0;
    FRESULT fr = f_open(&f, path, FA_READ);
    if (fr != FR_OK) return FRESULT_str(fr);
    const char *err = NULL;
    if (ends_with(path, ".HEX")) {
        err = load_hex(&f, lo, hi, start);
    } else {
        uint32_t size = f_size(&f);
        if ((uint32_t)addr + size > 0x10000u) err = "the file goes beyond FFFFh";
        uint32_t done = 0;
        while (!err && done < size) {
            UINT br;
            fr = f_read(&f, buf, sizeof(buf), &br);
            if (fr != FR_OK) err = FRESULT_str(fr);
            else if (br == 0) err = "the file is shorter than its size";
            else err = sapimem_write((uint16_t)(addr + done), buf, br);
            done += br;
        }
        *lo = addr;
        *hi = (uint32_t)addr + done;
        *start = addr;
    }
    f_close(&f);
    if (!err && *hi == 0) err = "no data in the file";
    return err;
}

const char *sapimem_go(uint16_t addr) {
    if (debug_stopped()) return "the program is stopped by the debugger: 'debug go' first";
    uint8_t old[3], jp[3] = {0xC3, (uint8_t)addr, (uint8_t)(addr >> 8)}, now[3];
    const char *err = sapimem_read(0x66, old, 3);
    if (!err) err = sapimem_write(0x66, jp, 3);
    if (err) {
        sapimem_write(0x66, old, 3);
        return err;
    }
    // a plain pulse: an NMI taken twice (2026-10-23, docs/funkce/debug.md "Dvojité NMI": a second edge some us
    // later) jumps to addr again before the program has done anything, nothing returns to the interrupted code
    if (!dpi_bus_nmi()) {
        sapimem_write(0x66, old, 3);
        return "no NMI on this card (or the wrong board)";
    }
    sleep_ms(2);                                    // the Z80 takes the NMI after the instruction it is in
    err = sapimem_read(0x66, now, 3);
    if (!err && !memcmp(now, jp, 3)) err = sapimem_write(0x66, old, 3);   // unless the program wrote there
    return err;
}

const char *sapimem_cpm_tpa(uint16_t *top) {
    uint8_t z[8];
    const char *err = sapimem_read(0, z, sizeof(z));
    if (err) return err;
    uint16_t bdos = (uint16_t)(z[6] | z[7] << 8);
    if (z[0] != 0xC3 || z[5] != 0xC3 || bdos < 0x1000) return "no CP/M in the memory of SAPI (0000h, 0005h are not JP)";
    *top = (uint16_t)(bdos - 6u - 0x800u);          // CP/M 2.2: the BDOS 6 bytes under its entry, the CCP 2 KB under it
    return NULL;
}

// One CP/M FCB from a command line word, as the CCP fills it: [d:]name[.typ], '*' fills with '?'.
// fcb: 12 bytes (drive, name 8, type 3); the bytes after them are cleared by the caller.
static void fcb_fill(uint8_t *fcb, const char *w) {
    memset(fcb, ' ', 12);
    fcb[0] = 0;
    if (w[0] && w[1] == ':') {
        fcb[0] = (uint8_t)(toupper((unsigned char)w[0]) - 'A' + 1);
        w += 2;
    }
    for (int part = 0, i = 1, end = 9; part < 2; part++, i = 9, end = 12) {
        while (*w && *w != '.') {
            if (*w == '*') {
                while (i < end) fcb[i++] = '?';
            } else if (i < end) {
                fcb[i++] = (uint8_t)toupper((unsigned char)*w);
            }
            w++;
        }
        if (*w == '.') w++;
    }
}

#define STUB_LEN SAPIMEM_CPM_STUB
#define STUB_HERE 44                    // the stub took the NMI (1)
#define STUB_GO 45                      // the DPI: on (1)

const char *sapimem_cpm_start(int argc, char **argv, uint32_t end) {
    uint16_t top;
    const char *err = sapimem_cpm_tpa(&top);
    if (err) return err;
    uint16_t s = (uint16_t)(top - STUB_LEN);        // the stub just under the CCP
    if (end > s) return "the program reaches the CCP";

    // the low page as the CCP would leave it: 005Ch..00FFh
    uint8_t page[0x100 - 0x5C];
    memset(page, 0, sizeof(page));
    fcb_fill(page, argc > 0 ? argv[0] : "");                // 005Ch
    fcb_fill(page + 0x10, argc > 1 ? argv[1] : "");         // 006Ch
    uint8_t *tail = page + (0x80 - 0x5C);
    int n = 0;
    for (int i = 0; i < argc; i++) {                        // " ARG1 ARG2" in capitals, 0 after it
        if (n < 126) tail[1 + n++] = ' ';
        for (const char *p = argv[i]; *p && n < 126; p++) tail[1 + n++] = (uint8_t)toupper((unsigned char)*p);
    }
    tail[0] = (uint8_t)n;

    // An NMI taken twice (2026-10-23, docs/funkce/debug.md "Dvojité NMI"): after the stub has put FCB 1 back at
    // 0066h a second NMI would run the FCB. So /INT1 stays low until the stub says HERE and waits; then RETN at
    // 0066h, /INT1 high (an NMI from the rising edge goes straight back into the wait), and GO. The interrupts of the
    // CCP come from LD A,I before any second NMI could clear IFF2.
    const uint8_t *fcb66 = page + (0x66 - 0x5C);
    const uint16_t here = (uint16_t)(s + STUB_HERE), go = (uint16_t)(s + STUB_GO), reti = (uint16_t)(s + 42);
    const uint8_t stub[] = {
        0xED, 0x7B, 0x06, 0x00,                 // ld sp,(0006h)
        0xED, 0x57,                             // ld a,i           P/V = IFF2: the interrupts of the CCP
        0xF5,                                   // push af
        0x3E, 0x01,                             // ld a,1
        0x32, (uint8_t)here, (uint8_t)(here >> 8),      // ld (HERE),a
        0x3A, (uint8_t)go, (uint8_t)(go >> 8),  // wait: ld a,(GO)
        0xB7,                                   // or a
        0x28, 0xFA,                             // jr z,wait
        0x21, fcb66[0], fcb66[1],               // ld hl,FCB 1 bytes 10, 11
        0x22, 0x66, 0x00,                       // ld (0066h),hl
        0x3E, fcb66[2],                         // ld a,FCB 1 byte 12
        0x32, 0x68, 0x00,                       // ld (0068h),a
        0xF1,                                   // pop af
        0x21, 0x00, 0x00,                       // ld hl,0
        0xE5,                                   // push hl          return to the warm boot
        0x21, 0x00, 0x01,                       // ld hl,0100h
        0xE5,                                   // push hl
        0xE2, (uint8_t)reti, (uint8_t)(reti >> 8),      // jp po,RET        the interrupts were off
        0xFB,                                   // ei
        0xED, 0x45,                             // RET: retn        to 0100h
        0x00, 0x00,                             // HERE, GO
    };
    _Static_assert(sizeof(stub) == STUB_LEN, "STUB_LEN");
    const uint8_t jp[3] = {0xC3, (uint8_t)s, (uint8_t)(s >> 8)};
    err = sapimem_write(s, stub, sizeof(stub));
    if (!err) err = sapimem_write(0x5C, page, sizeof(page));
    if (!err) err = sapimem_write(0x66, jp, 3);    // jp stub, over FCB 1 until the stub puts it back
    if (err) return err;
    if (!dpi_bus_nmi_hold(true)) {
        sapimem_write(0x66, fcb66, 3);
        return "no NMI on this card (or the wrong board)";
    }
    uint8_t st = 0;
    for (int i = 0; i < 60 && st != 1; i++) {      // the stub is there within microseconds; up to 300 ms
        sleep_ms(5);
        if (sapimem_read(here, &st, 1)) st = 0;
    }
    static const uint8_t retn[2] = {0xED, 0x45}, one = 1;
    if (st == 1) err = sapimem_write(0x66, retn, 2);
    dpi_bus_nmi_hold(false);
    if (st != 1) {
        sapimem_write(0x66, fcb66, 3);
        return "the Z80 did not take the NMI (no RAM at 0066h? the stack of the CCP gone?)";
    }
    busy_wait_us(200);                              // an NMI from the rising edge of /INT1 is back in the wait
    if (!err) err = sapimem_write(go, &one, 1);     // the stub puts FCB 1 back over RETN and goes to 0100h
    return err;
}

#define MAP_PORT   0x63u                // RAM-1V (and ZRMD-1 with JP2): b6 MAP1, b7 MAP2; ZRMD-1: b0-5 = A16-A21
#define MAPPED_MAX 1024u                // one bus hold: ~4 ms with the slow strobe (Pico interrupts off)

// MAP1 | MAP2 << 1 as the status register U6 reads the bus now (only within a bus hold)
static uint8_t map_now(void) {
    uint8_t st = dpi1_status_raw();
    return (uint8_t)(((st & DPI1_S_MAP1) ? 1u : 0u) | ((st & DPI1_S_MAP2) ? 2u : 0u));
}
const char *sapimem_mapped(uint8_t map, uint16_t addr, const uint8_t *w, uint8_t *d, uint32_t n, uint8_t *seen) {
    if (n > MAPPED_MAX || (uint32_t)addr + n > 0x10000u) return "at most 1 KB, within 64 KB";
    zrd_shadow_t sh = zrd_shadow();
    if (sh.accesses && time_us_32() - sh.last_access_us < 50000u) return "the Z80 is using the RAM disk now, try later";
    bm_init();
    const char *err = bm_begin_retry(2000);                   // interrupts off from here: the shadow cannot change
    if (err) return err;
    sh = zrd_shadow();
    uint8_t back = sh.known63 ? sh.r63 : (uint8_t)(map_now() << 6);     // as the Z80 left it (bank of ZRMD-1 too)
    bm_out(MAP_PORT, (uint8_t)((back & 0x3Fu) | (map & 0xC0u)));
    uint8_t latch = dpi1_latch();
    if (memwin_ram()) {                 // RAM-1V emulated by the DPI: it drives MAP1/MAP2, its hole follows
        dpi1_latch_raw((uint8_t)((latch & ~(DPI1_L_MAP1 | DPI1_L_MAP2)) | dpi1_map_bits(map)));
        memwin_bm_map(map & 0xC0u);
    }
    busy_wait_us(1);
    *seen = map_now();
    bm_mem_slow(true);                              // the graphics cards answer in their windows (CGA-1V, AND-1V)
    if (w) {
        for (uint32_t i = 0; i < n; i++) bm_mem_write((uint16_t)(addr + i), w[i]);
    }
    for (uint32_t i = 0; i < n; i++) d[i] = bm_mem_read((uint16_t)(addr + i));
    bm_mem_slow(false);
    if (memwin_ram()) {
        memwin_bm_map(-1);
        dpi1_latch_raw(latch);
    }
    bm_out(MAP_PORT, back);
    busy_wait_us(1);
    uint8_t after = map_now();
    err = bm_end();
    if (!err && after != (uint8_t)(back >> 6)) err = "MAP1/MAP2 did not come back (U6)";
    return err;
}

const char *sapimem_probe(uint8_t map, uint16_t addr, uint16_t step, uint32_t n, bool slow, uint8_t *a, uint8_t *b,
                          uint8_t *seen) {
    if (n > 256 || !step || (uint32_t)addr + (n - 1) * step > 0xFFFFu) return "at most 256 bytes, within 64 KB";
    bool switched = map != 0xFFu;
    zrd_shadow_t sh = zrd_shadow();
    if (switched && sh.accesses && time_us_32() - sh.last_access_us < 50000u)
        return "the Z80 is using the RAM disk now, try later";
    bm_init();
    const char *err = bm_begin_retry(2000);                   // interrupts off from here: the shadow cannot change
    if (err) return err;
    sh = zrd_shadow();
    uint8_t back = sh.known63 ? sh.r63 : (uint8_t)(map_now() << 6);
    uint8_t latch = dpi1_latch();
    if (switched) {
        bm_out(MAP_PORT, (uint8_t)((back & 0x3Fu) | (map & 0xC0u)));
        if (memwin_ram()) {
            dpi1_latch_raw((uint8_t)((latch & ~(DPI1_L_MAP1 | DPI1_L_MAP2)) | dpi1_map_bits(map)));
            memwin_bm_map(map & 0xC0u);
        }
        busy_wait_us(1);
    }
    *seen = map_now();
    bm_mem_slow(slow);
    for (uint32_t i = 0; i < n; i++) {
        uint16_t x = (uint16_t)(addr + i * step);
        a[i] = bm_mem_read_charged(x, 0x00);
        b[i] = bm_mem_read_charged(x, 0xFF);
    }
    bm_mem_slow(false);
    if (switched) {
        if (memwin_ram()) {
            memwin_bm_map(-1);
            dpi1_latch_raw(latch);
        }
        bm_out(MAP_PORT, back);
        busy_wait_us(1);
    }
    uint8_t after = map_now();
    err = bm_end();
    if (!err && switched && after != (uint8_t)(back >> 6)) err = "MAP1/MAP2 did not come back (U6)";
    return err;
}

// 0000h-BFFFh is never a hole of the RAM-1V; the graphics cards are not there. One byte may be the ROM of the JPR-1V
// at 0000h right after a reset, so a card needs SAPIMEM_RAM_CARD of them (a RAM-1V answers all 12, 2026-10-21).
const char *sapimem_ram_card(int *answers) {
    uint8_t a[SAPIMEM_RAM_PROBES], b[SAPIMEM_RAM_PROBES], seen;
    *answers = 0;
    const char *err = sapimem_probe(0xFFu, 0x0000, 0x1000, SAPIMEM_RAM_PROBES, false, a, b, &seen);
    if (err) return err;
    for (int i = 0; i < SAPIMEM_RAM_PROBES; i++) *answers += a[i] == b[i];
    return NULL;
}

// The RAM-1V emulated while the card RAM-1V is in the rack too: both drive D0-D7 on every read and the Z80 reads the
// AND of the two. CP/M still runs (the writes of the Z80 go to both), but what the DPI writes by bus master (the NMI
// jump at 0066h, 'bus run') comes out wrong (2026-10-21: the card forgotten in the rack for an hour).
#define R1_DELAY_US 1000000u
#define R1_TRIES 10
static int r1_state = -1, r1_answers, r1_tries;
static uint32_t r1_due_us;

void sapimem_ram1v_poll(bool running) {
    if (r1_state < 0) {                 // the first call: on, or turned off by the guard before the last start?
        char v[4];
        r1_state = memwin_ram() ? SAPIMEM_R1_WAIT : SAPIMEM_R1_OFF;
        if (!memwin_ram() && config_get("card.ram1v", "stopped", v, sizeof(v)) && atoi(v) > 0) {
            r1_state = SAPIMEM_R1_STOPPED;
            r1_answers = atoi(v);
            config_problem("RAM-1V emulation off: the card RAM-1V answered in the rack ('bus ram1v on' when it is "
                           "out, 'bus ram1v off' clears this)");
        }
    }
    if (!memwin_ram()) return;
    if (!running) {
        if (r1_state != SAPIMEM_R1_STOPPED) r1_state = SAPIMEM_R1_WAIT;
        r1_tries = 0;
        r1_due_us = 0;
        return;
    }
    if (r1_state != SAPIMEM_R1_WAIT) return;
    uint32_t now = time_us_32();
    if (!r1_due_us) {
        r1_due_us = (now + R1_DELAY_US) | 1u;
        return;
    }
    if ((int32_t)(now - r1_due_us) < 0 || dpi_bus_power_on_held()) return;
    const char *err = sapimem_ram_card(&r1_answers);
    if (err) {
        if (++r1_tries < R1_TRIES) {
            r1_due_us = (now + R1_DELAY_US) | 1u;
        } else {
            r1_state = SAPIMEM_R1_UNCHECKED;
            config_log("RAM-1V emulated: the card RAM-1V not checked (%s)", err);
        }
        return;
    }
    if (r1_answers < SAPIMEM_RAM_CARD) {
        r1_state = SAPIMEM_R1_OK;
        return;
    }
    r1_state = SAPIMEM_R1_STOPPED;
    config_problem("RAM-1V emulation off: a memory answers in 0000h-BFFFh too (%d of %d bytes, the card RAM-1V in "
                   "the rack?), both drove the bus; the DPI restarts without it", r1_answers, SAPIMEM_RAM_PROBES);
    char v[4];
    snprintf(v, sizeof(v), "%d", r1_answers);       // how many bytes answered, for 'status' after the restart
    repo_config_set("card.ram1v", "enable", "0");
    repo_config_set("card.ram1v", "stopped", v);
    commands_restart_soon();
}

int sapimem_ram1v_state(int *answers) {
    if (answers) *answers = r1_answers;
    return r1_state < 0 ? (memwin_ram() ? SAPIMEM_R1_WAIT : SAPIMEM_R1_OFF) : r1_state;
}

void sapimem_ram1v_clear(void) {
    char v[4];
    if (config_get("card.ram1v", "stopped", v, sizeof(v)) && atoi(v) > 0) repo_config_set("card.ram1v", "stopped", "0");
    if (r1_state == SAPIMEM_R1_STOPPED && !memwin_ram()) r1_state = SAPIMEM_R1_OFF;
}

static uint8_t say_saved[SAY_LEN], say_shown[SAY_LEN];
static bool say_have;

const char *sapimem_say(const char *text) {
    uint8_t now[SAY_LEN];
    const char *err = sapimem_read(SAY_ADDR, now, SAY_LEN);
    if (err) return err;
    if (say_have && memcmp(now, say_shown, SAY_LEN)) say_have = false;    // scrolled away or overwritten
    if (!text) {
        if (!say_have) return NULL;                 // nothing of ours on the screen
        say_have = false;
        return sapimem_write(SAY_ADDR, say_saved, SAY_LEN);
    }
    if (!say_have) memcpy(say_saved, now, SAY_LEN);
    // a bar of full blocks with the text inside: "### text #####..."
    uint8_t koi[2 * SAY_LEN];                       // the bar takes 58 characters, the rest is cut off
    utf8_to_koi8(text, koi, sizeof(koi));
    memset(say_shown, BLOCK, SAY_LEN);
    int i = 3;
    say_shown[i++] = ' ';
    for (const uint8_t *p = koi; *p && i < SAY_LEN - 2; p++) say_shown[i++] = *p;
    say_shown[i] = ' ';
    err = sapimem_write(SAY_ADDR, say_shown, SAY_LEN);
    say_have = !err;
    return err;
}

#endif
