// bench test: a destructive test of the physical cards in the rack (benchtest.h, docs/funkce/benchtest.md).
//
// Decided with Martin 2026-10-19 (docs/plan.md, item 2): the Z80 stands while the cards are tested, nothing of the
// memory is kept, SAPI is reset at the end; only ZRMD-1 is saved to the SD card first and loaded back after.
// A bus master session runs with the interrupts of the Pico off (bm.h), so the test is many short sessions from the
// main loop; in between the Z80 sits in DI; HALT (started by NMI, sapimem_go): it only reads, the refresh goes on.
// Facts of the cards: SAPIemu docs/desky (MPH-1V, DSM-1V, JPR-1V, RAM-1V, AND-1V, CGA-1V, ZRMD-1).
// The questions (is the picture right, did a tone sound, press a key) wait for 'bench yes' / 'bench no' (console,
// web, MCP); some see the answer themselves (a key, the fire button).

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "benchtest.h"
#include "shell.h"
#include "config.h"
#include "cards.h"
#include "dpi_bus.h"
#include "bm.h"
#include "commands.h"
#include "sapimem.h"
#include "memwin.h"
#include "zrdhw.h"
#include "memz80.h"
#include "debug.h"

#define MAX_CARDS 8                     // a test of up to 8 cards of [bench] (~1 KB of static RAM)
#define CHUNK 256                       // bytes per bus master session (the slow strobe: ~0.5 ms)
#define SESSIONS 4                      // sessions per pass of the main loop
#define HALT_AT 0x0040                  // DI; HALT
#define KEY_AT 0x8000                   // the keyboard program of the JPR-1V test, its result at 8100h
#define BACKUP "/ZRMD/BTEST.BIN"        // ZRMD-1 before the test
#define ASK_TIMEOUT_MS 60000u           // a question that waits for an action (a key, the fire button); 20 s were
                                        // too short when the question goes through a chat (2026-10-20)

typedef enum { R_NONE, R_OK, R_FAIL, R_SKIP } result_t;
typedef enum { K_RAM, K_AND, K_CGA, K_ZRMD, K_MPH, K_DSM, K_JPR, K_OTHER } kind_t;

typedef struct {
    char name[18];
    kind_t kind;
    uint8_t lo[4], hi[4];               // its port ranges of [bench] 'ports'
    int nr;
    uint8_t r;                          // result_t
    char text[100];
} tcard_t;

static tcard_t card[MAX_CARDS];
static int n_cards;

typedef enum { S_IDLE, S_CONFIRM, S_HALT, S_CARDS, S_DONE } state_t;

static struct {
    state_t s;
    int c;                              // the card being tested
    int step, pass;
    uint32_t pos, lo, hi;               // a memory pass
    uint32_t errs, first;
    int first_pass;                     // the pass of the first wrong byte (mem_result)
    uint8_t bits;
    bool slow;
    uint32_t t0, v1, v2;
    char q[384];                        // the question, "" = none
    int answer;                         // -1 none yet, 0 no, 1 yes
    bool (*detect)(void);               // a question that sees the answer itself (polled)
    bool touched;                       // something was written: reset at the end
    uint8_t wp;                         // ZRMD-1: write-protected MBs (bit per MB)
    uint32_t started_ms;
} st;

bool benchtest_running(void) {
    return st.s != S_IDLE && st.s != S_DONE;
}

static void set(tcard_t *c, result_t r, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void set(tcard_t *c, result_t r, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(c->text, sizeof(c->text), fmt, ap);
    va_end(ap);
    c->r = (uint8_t)r;
    static const char *const word[] = {"", "ok", "FAILED", "skipped"};
    printf("\nbench test %s: %s: %s\n", c->name, word[r], c->text);
    config_log("bench test %s: %s: %s", c->name, word[r], c->text);
}

static void ask(bool (*detect)(void), const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void ask(bool (*detect)(void), const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(st.q, sizeof(st.q), fmt, ap);
    va_end(ap);
    st.answer = -1;
    st.detect = detect;
    st.t0 = to_ms_since_boot(get_absolute_time());
    printf("\nbench test: %s  ('bench yes' / 'bench no')\n", st.q);
}

// the answer: -1 still waiting, 0 no (or the time is up for a detect), 1 yes
static int answered(void) {
    static uint32_t last_ms;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (st.answer < 0 && st.detect && now - last_ms >= 50u) {    // a bus master read at most every 50 ms
        last_ms = now;
        if (st.detect()) st.answer = 1;
        else if (to_ms_since_boot(get_absolute_time()) - st.t0 > ASK_TIMEOUT_MS) st.answer = 0;
    }
    if (st.answer >= 0) st.q[0] = 0;
    return st.answer;
}

void benchtest_answer(bool yes) {
    if (!st.q[0]) {
        printf("bench test: no question waits\n");
        return;
    }
    st.answer = yes ? 1 : 0;
}

static kind_t kind_of(const char *n) {
    static const struct {
        const char *prefix;
        kind_t k;
    } t[] = {{"RAM-", K_RAM}, {"AND-", K_AND}, {"CGA-", K_CGA}, {"ZRMD-1", K_ZRMD}, {"MPH-1", K_MPH},
             {"DSM-1", K_DSM}, {"JPR-", K_JPR}};
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        if (!strncasecmp(n, t[i].prefix, strlen(t[i].prefix))) return t[i].k;
    }
    return K_OTHER;
}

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

#if defined(DPI_BOARD_DPI1)

// ---- the bus ----

static const char *bus_err;

static bool bus(void) {
    bm_init();
    bus_err = bm_begin_retry(2000);
    return !bus_err;
}

static void bus_end(void) {
    const char *e = bm_end();
    if (e && !bus_err) bus_err = e;
}

static void out1(uint8_t port, uint8_t v) {             // one I/O write in a session of its own
    if (bus()) {
        bm_out(port, v);
        bus_end();
    }
}

// ---- memory: 4 passes of a pattern over [lo, hi], then March C- twice ----
//
// Passes 0-3: the pattern of the address written everywhere, read everywhere, then its inverse (stuck bits, address
// lines: two addresses one bit apart have other patterns). Then March C- (2026-10-20, Martin: "so that it is checked
// that it really works", docs/plan.md point 9): up w0; up r0 w1; up r1 w0; down r0 w1; down r1 w0; down r0, once with
// 0/1 = the pattern / its inverse, once with 00h/FFh. It also finds cells that change when another one is written
// (coupling) and decoder faults in both directions. 10 accesses a byte per March, so about 6 times the 4 passes.

#define PASSES 4
#define MARCH 6                                         // elements of March C-
#define ALL_PASSES (PASSES + 2 * MARCH)

static const struct { bool down; int8_t r, w; } march[MARCH] = {   // r, w: the value 0 or 1 read / written, -1 none
    {false, -1, 0}, {false, 0, 1}, {false, 1, 0}, {true, 0, 1}, {true, 1, 0}, {true, 0, -1}};

static uint8_t pat(uint32_t a, int pass) {
    uint8_t v = (uint8_t)(a ^ (a >> 8) ^ (a >> 16) ^ 0x5Au);
    return pass >= 2 ? (uint8_t)~v : v;                 // passes 0, 1: write, read; 2, 3: the inverse
}

static uint8_t march_val(uint32_t a, int bg, int bit) { // bg 0: the pattern and its inverse, 1: 00h and FFh
    if (bg) return bit ? 0xFF : 0x00;
    uint8_t v = pat(a, 0);
    return bit ? (uint8_t)~v : v;
}

static void mem_begin(uint32_t lo, uint32_t hi, bool slow) {
    st.lo = lo;
    st.hi = hi;
    st.pos = lo;
    st.pass = 0;
    st.slow = slow;
}

static void wrong(uint32_t a, uint8_t got, uint8_t want) {
    if (!st.errs++) {
        st.first = a;
        st.first_pass = st.pass;                        // where the first one came (mem_result)
    }
    st.bits |= (uint8_t)(got ^ want);
}

// one piece (up to CHUNK addresses) of the pass st.pass; true when the pass is through
static bool mem_piece(void) {
    if (st.pass < PASSES) {
        uint32_t end = st.pos + CHUNK - 1 > st.hi ? st.hi : st.pos + CHUNK - 1;
        for (uint32_t a = st.pos; a <= end; a++) {
            uint8_t want = pat(a, st.pass);
            if (!(st.pass & 1)) {
                bm_mem_write((uint16_t)a, want);
            } else {
                uint8_t got = bm_mem_read((uint16_t)a);
                if (got != want) wrong(a, got, want);
            }
        }
        st.pos = end + 1;
        return end == st.hi;
    }
    int k = st.pass - PASSES, bg = k / MARCH;           // March C-: each address read and written before the next
    bool down = march[k % MARCH].down;
    int r = march[k % MARCH].r, w = march[k % MARCH].w;
    for (int n = 0; n < CHUNK; n++) {
        uint32_t a = st.pos;
        if (r >= 0) {
            uint8_t want = march_val(a, bg, r), got = bm_mem_read((uint16_t)a);
            if (got != want) wrong(a, got, want);
        }
        if (w >= 0) bm_mem_write((uint16_t)a, march_val(a, bg, w));
        if (a == (down ? st.lo : st.hi)) return true;
        st.pos = down ? a - 1 : a + 1;
    }
    return false;
}

// the next pieces of all the passes; true when all are done (st.errs, st.first, st.bits)
static bool mem_passes(void) {
    for (int s = 0; s < SESSIONS && st.pass < ALL_PASSES; s++) {
        if (!bus()) return true;
        bm_mem_slow(st.slow);
        bool through = mem_piece();
        bm_mem_slow(false);
        bus_end();
        st.touched = true;
        if (through) {
            st.pass++;
            bool down = st.pass >= PASSES && st.pass < ALL_PASSES && march[(st.pass - PASSES) % MARCH].down;
            st.pos = down ? st.hi : st.lo;
        }
    }
    return st.pass >= ALL_PASSES || bus_err;
}

static void mem_result(tcard_t *c, const char *what) {
    if (bus_err) {
        set(c, R_FAIL, "bus master: %s", bus_err);
    } else if (st.errs) {
        char where[40];
        int k = st.first_pass - PASSES;
        if (k < 0) snprintf(where, sizeof(where), "pass %d", st.first_pass + 1);
        else snprintf(where, sizeof(where), "March C- element %d (%s)", k % MARCH + 1, k < MARCH ? "pattern" : "00h/FFh");
        set(c, R_FAIL, "%s: %lu bytes wrong, the first at %04lXh in %s, bits %02Xh", what, (unsigned long)st.errs,
            (unsigned long)st.first, where, st.bits);
    }
}

static void mem_reset_counts(void) {
    st.errs = 0;
    st.first = 0;
    st.bits = 0;
}

// ---- memory at the full speed of the Z80 (2026-10-20, docs/plan.md point 9) ----
//
// tests/z80/memz80.asm (firmware/memz80.h, tools/gen_memz80.py) runs the same elements as mem_passes on the Z80:
// the bus master reads with a strobe of 600 ns, the Z80 at 4 MHz in about 375 ns, and through RDY of the graphics
// cards. The program sits at 8000h or 0100h, outside the range it tests; its block at +2: lo, hi, then the results.

#define MZ_RUN_MS 180000u               // a run at most (RAM-1V half: ~20 s)
#define MZ_ERRS 6                       // the results in the block of the program
#define MZ_DONE 11

static uint16_t mz_org;
static uint32_t mz_ms;

static const char *mz_start(uint16_t org, uint16_t lo, uint16_t hi) {
    static uint8_t prog[sizeof(memz80_8000)];
    memcpy(prog, org == 0x8000 ? memz80_8000 : memz80_0100, sizeof(prog));
    prog[2] = (uint8_t)lo;
    prog[3] = (uint8_t)(lo >> 8);
    prog[4] = (uint8_t)hi;
    prog[5] = (uint8_t)(hi >> 8);
    mz_org = org;
    mz_ms = to_ms_since_boot(get_absolute_time());
    st.touched = true;
    const char *e = sapimem_write(org, prog, sizeof(prog));
    return e ? e : sapimem_go(org);
}

// -1: still running; else done (0) or not (1: c has the result)
static int mz_poll(tcard_t *c, const char *what) {
    static uint32_t last;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (now - last < 200u) return -1;
    last = now;
    uint8_t r[8];
    const char *e = sapimem_read((uint16_t)(mz_org + MZ_ERRS), r, sizeof(r));
    if (e) {
        set(c, R_FAIL, "%s on the Z80: the bus master could not read the result (%s)", what, e);
        return 1;
    }
    if (r[MZ_DONE - MZ_ERRS] != 1) {
        if (now - mz_ms < MZ_RUN_MS) return -1;
        set(c, R_FAIL, "%s on the Z80: not through in %u s", what, MZ_RUN_MS / 1000u);
        return 1;
    }
    uint32_t errs = r[0] | (uint32_t)r[1] << 8, first = r[2] | (uint32_t)r[3] << 8;
    int el = r[6];
    if (errs) {
        char where[40];
        if (el < PASSES) snprintf(where, sizeof(where), "pass %d", el + 1);
        else snprintf(where, sizeof(where), "March C- element %d (%s)", (el - PASSES) % MARCH + 1,
                      el - PASSES < MARCH ? "pattern" : "00h/FFh");
        set(c, R_FAIL, "%s on the Z80: %lu%s bytes wrong, the first at %04lXh in %s, bits %02Xh", what,
            (unsigned long)errs, errs == 0xFFFF ? "+" : "", (unsigned long)first, where, r[4]);
        return 1;
    }
    return 0;
}

// the Z80 back into DI; HALT at 0040h (a test on the Z80 may have overwritten it)
static void halt_again(void) {
    static const uint8_t halt[] = {0xF3, 0x76};
    if (!sapimem_write(HALT_AT, halt, 2)) sapimem_go(HALT_AT);
}

// ---- RAM-1V: 0000h-F7FFh with MAP1 = MAP2 = L ----

static bool test_ram(tcard_t *c) {
    switch (st.step) {
    case 0:
        if (memwin_ram()) {
            set(c, R_SKIP, "the DPI is the RAM-1V ([card.ram1v]), not a card");
            return true;
        }
        out1(0x63, 0x00);                                   // MAP1 = MAP2 = L
        mem_reset_counts();
        mem_begin(0x0000, 0xF7FF, false);
        st.step = 1;
        return false;
    case 1: {
        if (!mem_passes()) return false;
        mem_result(c, "0000h-F7FFh");
        if (bus_err || st.errs) return true;
        const char *e = mz_start(0x8000, 0x0000, 0x7FFF);  // the program at 8000h tests the lower half
        if (e) {
            set(c, R_FAIL, "the test on the Z80: %s", e);
            return true;
        }
        st.step = 2;
        return false;
    }
    case 2: {
        int r = mz_poll(c, "0000h-7FFFh");
        if (r < 0) return false;
        if (r) {
            halt_again();
            return true;
        }
        const char *e = mz_start(0x0100, 0x8000, 0xF7FF);  // the program at 0100h the upper one
        if (e) {
            set(c, R_FAIL, "the test on the Z80: %s", e);
            return true;
        }
        st.step = 3;
        return false;
    }
    default: {
        int r = mz_poll(c, "8000h-F7FFh");
        if (r < 0) return false;
        halt_again();
        if (!r) set(c, R_OK, "0000h-F7FFh (62 KB): 4 passes and March C- x2, by bus master and on the Z80 at full speed");
        return true;
    }
    }
}

// ---- AND-1V: F800h-FFFFh (MAP1 = L), slow strobe; then a picture and a question ----

static bool test_and(tcard_t *c) {
    switch (st.step) {
    case 0:
        out1(0x63, 0x00);
        mem_reset_counts();
        mem_begin(0xF800, 0xFFFF, true);
        st.step = 1;
        return false;
    case 1: {
        if (!mem_passes()) return false;
        if (bus_err || st.errs) {
            mem_result(c, "F800h-FFFFh");
            return true;
        }
        const char *e = mz_start(0x0100, 0xF800, 0xFFFF);  // the Z80 through the RDY of the card
        if (e) {
            set(c, R_FAIL, "the test on the Z80: %s", e);
            return true;
        }
        st.step = 3;
        return false;
    }
    case 3: {
        int r = mz_poll(c, "F800h-FFFFh");
        if (r < 0) return false;
        halt_again();
        if (r) return true;
        {
            // 64 x 20 visible (SAPIemu docs/desky/AND-1V.md). The edges numbered so the whole picture is seen to be on
            // the monitor (Martin 2026-10-20): column numbers 0-9 over and over in rows 0 and 19, row numbers in
            // columns 0 and 63, + in the corners, a free row and column next to them; inside the 256 characters in
            // rows 2-6, columns 2-61, a checkerboard in rows 8-17.
            uint8_t row[64];
            for (int r = 0; r < 20 && !bus_err; r++) {
                for (int k = 0; k < 64; k++) {
                    bool edge_r = r == 0 || r == 19, edge_k = k == 0 || k == 63, inside = k >= 2 && k <= 61;
                    int i = (r - 2) * 60 + k - 2;
                    if (edge_r && edge_k) row[k] = '+';
                    else if (edge_r) row[k] = (uint8_t)('0' + k % 10);
                    else if (edge_k) row[k] = (uint8_t)('0' + r % 10);
                    else if (inside && r >= 2 && r <= 6 && i < 256) row[k] = (uint8_t)i;
                    else if (inside && r >= 8 && r <= 17) row[k] = ((r + k) & 1) ? 0xBF : 0x20;
                    else row[k] = 0x20;
                }
                bus_err = sapimem_write((uint16_t)(0xF800 + r * 64), row, 64);
            }
        }
        if (bus_err) {
            set(c, R_FAIL, "bus master: %s", bus_err);
            return true;
        }
        ask(NULL, "AND-1V: + in all four corners, column numbers 0-9 along the top and bottom edge, row numbers 0-9 "
            "down both sides, all 256 characters inside and a checkerboard below. Is it all there and right?");
        st.step = 2;
        return false;
    }
    default: {
        int a = answered();
        if (a < 0) return false;
        if (a) set(c, R_OK, "F800h-FFFFh: bus master and Z80 tests; the picture with the numbered edges is right (user)");
        else set(c, R_FAIL, "F800h-FFFFh (2 KB) passed, but the picture is wrong (user)");
        return true;
    }
    }
}

// ---- CGA-1V: C000h-FFBFh (MAP1 = MAP2 = H) of both pages, the registers at FFC0h-FFFFh left out ----

#define CGA_CONFIG 0xFFFB
#define CGA_PAL_ADDR 0xFFFC
#define CGA_PAL_DATA 0xFFFD
#define CGA_COLMASK 0xFFFE

static void cga_reg(uint16_t a, uint8_t v) {
    if (bus()) {
        bm_mem_slow(true);
        bm_mem_write(a, v);
        bm_mem_slow(false);
        bus_end();
    }
}

// The test card (Martin 2026-10-20: like the TV test card of old: all the colours, graphics, the edges, the aspect).
// EGA 320 x 200, a byte = 4 dots: D7..D4 the dots (D7 the left one), D3..D0 the attribute of the four; the colour is
// palette[attribute * 2 + dot] with COLMASK 1Fh (SAPIemu docs/desky/CGA-1V.md). A dot is 2 x 2 VGA pixels, so square:
// the circles must be round.
#define TC_BAND_X0 32                                       // the bands in the middle: 8 steps of 32 dots
#define TC_BARS_Y0 56                                       // colour bars
#define TC_GREY_Y0 96                                       // grey steps
#define TC_FINE_Y0 116                                      // stripes of 1, 2, 4 and 8 dots
#define TC_BAND_Y1 136

static void tc_palette(void) {
    static const uint8_t bar[8][3] = {{0, 0, 0}, {0, 0, 63}, {0, 63, 0}, {0, 63, 63}, {63, 0, 0}, {63, 0, 63},
                                      {63, 63, 0}, {63, 63, 63}};
    if (!bus()) return;
    bm_mem_slow(true);
    bm_mem_write(CGA_PAL_ADDR, 0x00);
    for (int a = 0; a < 16; a++) {
        uint8_t off[3], on[3];
        if (a == 0) {                                       // the background: dark grey, the lines white
            memset(off, 12, 3);
            memset(on, 63, 3);
        } else if (a <= 8) {                                // the bars (1 = black also under the stripes)
            memcpy(off, bar[a - 1], 3);
            memset(on, a == 8 ? 0 : 63, 3);
        } else {                                            // greys 9..63, black is attribute 1
            memset(off, (a - 8) * 9, 3);
            memset(on, (a - 8) * 9 < 32 ? 63 : 0, 3);
        }
        for (int k = 0; k < 3; k++) bm_mem_write(CGA_PAL_DATA, off[k]);
        for (int k = 0; k < 3; k++) bm_mem_write(CGA_PAL_DATA, on[k]);
    }
    bm_mem_slow(false);
    bus_end();
}

static bool tc_in_band(int x, int y) {
    return x >= TC_BAND_X0 && x < TC_BAND_X0 + 256 && y >= TC_BARS_Y0 && y < TC_BAND_Y1;
}

static int tc_attr(int x, int y) {                          // the same for the 4 dots of a byte
    if (!tc_in_band(x, y)) return 0;
    int step = (x - TC_BAND_X0) / 32;
    if (y < TC_GREY_Y0) return 1 + step;
    if (y < TC_FINE_Y0) return step ? 8 + step : 1;
    return 1;
}

static bool tc_ring(int x, int y, int cx, int cy, int r) {
    int d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
    return d2 >= (r - 1) * (r - 1) && d2 <= (r + 1) * (r + 1);
}

static bool tc_dot(int x, int y) {
    if (x < 2 || x >= 318 || y < 2 || y >= 198) return true;           // the frame, 2 dots
    if ((x % 10 == 0 && (y < 6 || y >= 194)) || (y % 10 == 0 && (x < 6 || x >= 314))) return true;  // ticks
    if ((x % 50 == 0 && (y < 10 || y >= 190)) || (y % 50 == 0 && (x < 10 || x >= 310))) return true;
    if (tc_in_band(x, y) && y >= TC_FINE_Y0) return (x - TC_BAND_X0) >> ((x - TC_BAND_X0) / 64) & 1;
    if (tc_ring(x, y, 160, 100, 92)) return true;                      // the big circle
    if (tc_ring(x, y, 30, 30, 14) || tc_ring(x, y, 290, 30, 14) || tc_ring(x, y, 30, 170, 14) ||
        tc_ring(x, y, 290, 170, 14)) {
        return true;                                                    // the corners
    }
    if (tc_in_band(x, y)) return false;                                // no grid over the bars
    return x % 20 == 0 || y % 20 == 0;                                  // squares of 20 dots, the centre cross
}

static bool test_cga(tcard_t *c) {
    switch (st.step) {
    case 0:
        out1(0x63, 0xC0);
        cga_reg(CGA_CONFIG, 0x00);                          // EGA, page A shown and written
        mem_reset_counts();
        mem_begin(0xC000, 0xFFBF, true);
        st.step = 1;
        return false;
    case 1:
        if (!mem_passes()) return false;
        if (bus_err) {
            mem_result(c, "page A");
            return true;
        }
        st.v1 = st.errs;
        cga_reg(CGA_CONFIG, 0x02);                          // the CPU on page B
        mem_begin(0xC000, 0xFFBF, true);
        st.step = 2;
        return false;
    case 2: {
        if (!mem_passes()) return false;
        if (bus_err || st.errs) {
            mem_result(c, st.errs > st.v1 ? "page B" : "page A");
            return true;
        }
        cga_reg(CGA_CONFIG, 0x00);                          // the Z80 on page A, then B (MAP stays C0h)
        const char *e = mz_start(0x0100, 0xC000, 0xFFBF);
        if (e) {
            set(c, R_FAIL, "the test on the Z80: %s", e);
            return true;
        }
        st.step = 10;
        return false;
    }
    case 10: {
        int r = mz_poll(c, "page A");
        if (r < 0) return false;
        if (r) {
            halt_again();
            return true;
        }
        cga_reg(CGA_CONFIG, 0x02);
        const char *e = mz_start(0x0100, 0xC000, 0xFFBF);
        if (e) {
            set(c, R_FAIL, "the test on the Z80: %s", e);
            return true;
        }
        st.step = 11;
        return false;
    }
    case 11: {
        int r = mz_poll(c, "page B");
        if (r < 0) return false;
        halt_again();
        if (r) return true;
        // the test card on page A (tc_dot, tc_attr)
        cga_reg(CGA_CONFIG, 0x00);
        cga_reg(CGA_COLMASK, 0x1F);
        tc_palette();
        uint8_t row[80];
        for (int y = 0; y < 200 && !bus_err; y++) {
            for (int k = 0; k < 80; k++) {
                uint8_t b = (uint8_t)tc_attr(k * 4, y);
                for (int i = 0; i < 4; i++) {
                    if (tc_dot(k * 4 + i, y)) b |= (uint8_t)(0x80 >> i);
                }
                row[k] = b;
            }
            if (!bus()) break;
            bm_mem_slow(true);
            for (int k = 0; k < 80; k++) bm_mem_write((uint16_t)(0xC000 + y * 80 + k), row[k]);
            bm_mem_slow(false);
            bus_end();
        }
        if (bus_err) {
            set(c, R_FAIL, "bus master: %s", bus_err);
            return true;
        }
        ask(NULL, "CGA-1V: a test card: a white frame with ticks on all four edges, white squares on dark grey, a big "
            "round circle (not an oval) and four small ones in the corners; in the middle eight colour bars (black, "
            "blue, green, cyan, red, magenta, yellow, white), eight grey steps and stripes of 1, 2, 4 and 8 dots. "
            "Is it all there and right?");
        st.step = 3;
        return false;
    }
    default: {
        int a = answered();
        if (a < 0) return false;
        if (a) set(c, R_OK, "C000h-FFBFh, pages A and B: bus master and Z80 tests; the test card is right (user)");
        else set(c, R_FAIL, "the memory passed, but the test card is wrong (user)");
        return true;
    }
    }
}

// ---- ZRMD-1: saved, write protection per MB, 4 MB of patterns, loaded back; the clock 72421 read only ----

static uint8_t zp;                                          // its first port (60h)

static void zrd_addr(uint32_t a) {                          // in a session
    bm_out((uint8_t)(zp + 3), (uint8_t)((a >> 16) & 0x3F)); // A16-A21, MAP bits 0
    bm_out((uint8_t)(zp + 2), (uint8_t)(a >> 8));
    bm_out((uint8_t)(zp + 1), (uint8_t)a);
}

static bool zrd_job(const char *cmd) {
    static char a1[32];
    snprintf(a1, sizeof(a1), "%s", BACKUP);
    zrdhw_command(cmd, a1, NULL, NULL);
    return zrdhw_running();
}

static int rtc_port(const tcard_t *c) {
    for (int i = 0; i < c->nr; i++) {
        if (c->hi[i] - c->lo[i] == 15) return c->lo[i];
    }
    return -1;
}

static bool test_zrmd(tcard_t *c) {
    switch (st.step) {
    case 0:
        zp = c->lo[0];
        for (int i = 0; i < c->nr; i++) {
            if (c->hi[i] - c->lo[i] == 3) zp = c->lo[i];
        }
        if (!zrd_job("zrdsave")) {
            set(c, R_FAIL, "the backup to " BACKUP " did not start (ramdisk)");
            st.step = 10;
            return false;
        }
        printf("\nbench test %s: saving 4 MB to " BACKUP " first\n", c->name);
        st.step = 1;
        return false;
    case 1: {
        if (zrdhw_running()) return false;
        bool bad;
        const char *l = zrdhw_last(&bad);
        if (bad || !strstr(l, "saved to")) {
            set(c, R_FAIL, "the backup failed (%s): nothing written", l);
            st.step = 10;
            return false;
        }
        // write protection: per MB a byte written inverted, read back, put back
        st.wp = 0;
        if (!bus()) {
            set(c, R_FAIL, "bus master: %s", bus_err);
            st.step = 10;
            return false;
        }
        for (int mb = 0; mb < 4; mb++) {
            uint32_t a = (uint32_t)mb << 20;
            zrd_addr(a);
            uint8_t v = bm_in(zp);
            zrd_addr(a);
            bm_out(zp, (uint8_t)~v);
            zrd_addr(a);
            uint8_t w = bm_in(zp);
            zrd_addr(a);
            bm_out(zp, v);
            if (w == v) st.wp |= (uint8_t)(1u << mb);
        }
        bus_end();
        st.pos = 0;
        st.pass = 0;
        mem_reset_counts();
        st.step = 2;
        return false;
    }
    case 2:                                                 // pass 0 writes, pass 1 reads; 8 pages per main loop pass
        for (int s = 0; s < SESSIONS / 2 && st.pass < 2; s++) {
            if (!bus()) break;
            for (int p = 0; p < 4 && st.pass < 2; p++) {
                if (st.wp & (1u << (st.pos >> 20))) {       // write-protected MB: left out
                    st.pos = (st.pos | 0xFFFFFu) + 1u;
                } else {
                    zrd_addr(st.pos);
                    for (int k = 0; k < 256; k++) {
                        uint32_t a = st.pos + (uint32_t)k;
                        if (!st.pass) {
                            bm_out(zp, pat(a, 0));
                        } else {
                            uint8_t got = bm_in(zp);
                            if (got != pat(a, 0)) {
                                if (!st.errs++) st.first = a;
                                st.bits |= (uint8_t)(got ^ pat(a, 0));
                            }
                        }
                    }
                    st.touched = true;
                    st.pos += 256u;
                }
                if (st.pos >= 0x400000u) {
                    st.pos = 0;
                    st.pass++;
                }
            }
            bus_end();
        }
        if (bus_err) {
            set(c, R_FAIL, "bus master: %s", bus_err);
            st.step = 5;
            return false;
        }
        if (st.pass < 2) return false;
        st.v1 = st.errs;
        st.v2 = st.first;
        st.step = 5;
        return false;
    case 5:                                                 // back as it was
        if (!st.touched || !zrd_job("zrdload")) {
            st.step = 7;
            return false;
        }
        printf("\nbench test %s: loading " BACKUP " back\n", c->name);
        st.step = 6;
        return false;
    case 6:
        if (zrdhw_running()) return false;
        st.step = 7;
        return false;
    case 7: {
        bool bad = false;
        const char *l = st.touched ? zrdhw_last(&bad) : "";
        if (st.touched && (bad || !strstr(l, "loaded from"))) {
            set(c, R_FAIL, "LOADING THE BACKUP FAILED (%s): the data is in " BACKUP, l);
        } else if (c->r != R_FAIL) {
            char wp[24] = "";
            for (int mb = 0; mb < 4; mb++) {
                if (st.wp & (1u << mb)) snprintf(wp + strlen(wp), sizeof(wp) - strlen(wp), " S%d", mb + 1);
            }
            if (st.v1) set(c, R_FAIL, "%lu bytes wrong, the first at %06lXh, bits %02Xh; loaded back", (unsigned long)st.v1,
                           (unsigned long)st.v2, st.bits);
            else set(c, R_OK, "4 MB written and read back%s%s; loaded back", wp[0] ? ", write-protected:" : "", wp);
        }
        st.step = 10;
        return false;
    }
    case 10: {                                              // the clock: 16 registers, then the seconds again
        int rp = rtc_port(c);
        if (rp < 0) return true;
        uint8_t r[16];
        if (!bus()) return true;
        for (int i = 0; i < 16; i++) r[i] = bm_in((uint8_t)(rp + i)) & 0x0F;
        bus_end();
        static const uint8_t max[13] = {9, 5, 9, 5, 9, 2, 9, 3, 9, 1, 9, 9, 6};
        int bad = -1;
        for (int i = 0; i < 13 && bad < 0; i++) {
            if (r[i] > max[i]) bad = i;
        }
        st.v1 = r[0] + 10u * r[1];
        st.v2 = (uint32_t)((r[11] * 10 + r[10]) << 24 | (r[9] * 10 + r[8]) << 16 | (r[7] * 10 + r[6]) << 8 |
                           ((r[5] & 3) * 10 + r[4]));
        st.pos = (uint32_t)(r[3] * 10 + r[2]);
        if (bad >= 0) {
            snprintf(c->text + strlen(c->text), sizeof(c->text) - strlen(c->text), "; clock register %d = %d", bad, r[bad]);
            c->r = R_FAIL;
            return true;
        }
        st.t0 = to_ms_since_boot(get_absolute_time());
        st.step = 11;
        return false;
    }
    default: {                                              // 1.2 s later the seconds must have moved
        if (to_ms_since_boot(get_absolute_time()) - st.t0 < 1200u) return false;
        int rp = rtc_port(c);
        uint8_t s1 = 0, s10 = 0;
        if (bus()) {
            s1 = bm_in((uint8_t)rp) & 0x0F;
            s10 = bm_in((uint8_t)(rp + 1)) & 0x0F;
            bus_end();
        }
        bool runs = (uint32_t)(s1 + 10u * s10) != st.v1;
        snprintf(c->text + strlen(c->text), sizeof(c->text) - strlen(c->text), "; clock 20%02lu-%02lu-%02lu %02lu:%02lu %s",
                 (unsigned long)(st.v2 >> 24), (unsigned long)(st.v2 >> 16 & 0xFF), (unsigned long)(st.v2 >> 8 & 0xFF),
                 (unsigned long)(st.v2 & 0xFF), (unsigned long)st.pos, runs ? "runs" : "STANDS");
        if (!runs) c->r = R_FAIL;
        printf("\nbench test %s: %s\n", c->name, c->text);
        return true;
    }
    }
}

// ---- MPH-1V: STATUS, a counter of the 82C54, the timers of the YM3812, a tone, the fire button ----

static uint8_t mp;                                          // 50h

static void ym(uint8_t reg, uint8_t v) {                    // in a session: the waits of the YM3812
    bm_out((uint8_t)(mp + 6), reg);
    busy_wait_us(4);
    bm_out((uint8_t)(mp + 7), v);
    busy_wait_us(25);
}

static bool fire_pressed(void) {
    uint8_t v = 0xFF;
    if (bus()) {
        v = bm_in((uint8_t)(mp + 4));
        bus_end();
    }
    return !(v & 0x10);                                     // FL, D4, active 0
}

static uint32_t counter0(void) {                            // in a session: latch and read counter 0
    bm_out((uint8_t)(mp + 3), 0x00);
    uint32_t lo = bm_in(mp);
    return lo | (uint32_t)bm_in(mp) << 8;
}

// A short tune instead of a steady tone (Martin 2026-10-20: nicer), C5 E5 G5 C6, G5 C6, again after a pause until
// the answer. Channel 0, block 5: F-number = f * 2^15 / 49716 (0 = a rest).
static const struct { uint16_t fnum, ms; } tune[] = {{345, 150}, {434, 150}, {517, 150}, {690, 300}, {0, 100},
                                                     {517, 150}, {690, 600}, {0, 2500}};
static int tune_i;
static uint32_t tune_ms;
static uint8_t tune_b0;                                     // block and F-number bits 8-9 of the sounding note

static void tune_poll(void) {                               // the next note when its time is up
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (tune_i >= 0 && now - tune_ms < tune[tune_i].ms) return;
    tune_i = (tune_i + 1) % (int)(sizeof(tune) / sizeof(tune[0]));
    tune_ms = now;
    if (!bus()) return;
    uint16_t f = tune[tune_i].fnum;
    // Key off with the pitch of the note: B0h with only the block (as until 2026-10-20) dropped F-number bits 8-9,
    // the note fell by an octave or more while it died away, "a tinny tear" at the end of both phrases (Martin).
    ym(0xB0, tune_b0);
    if (f) {
        tune_b0 = (uint8_t)(0x14 | f >> 8);                 // block 5
        ym(0xA0, (uint8_t)f);
        ym(0xB0, (uint8_t)(0x20 | tune_b0));                // key on
    }
    bus_end();
}

static bool test_mph(tcard_t *c) {
    switch (st.step) {
    case 0: {
        mp = c->lo[0];
        if (!bus()) {
            set(c, R_FAIL, "bus master: %s", bus_err);
            return true;
        }
        uint8_t s = bm_in((uint8_t)(mp + 3));
        bm_out((uint8_t)(mp + 4), 0x08);                    // IEN: gate G0 on
        bm_out((uint8_t)(mp + 3), 0x34);                    // counter 0: mode 2, LSB then MSB
        bm_out(mp, 0xFF);
        bm_out(mp, 0xFF);
        busy_wait_us(100);
        st.v1 = counter0();
        st.t0 = time_us_32();
        bus_end();
        st.touched = true;
        if (s & 0x06) {
            set(c, R_FAIL, "STATUS 53h = %02Xh: D2 and D1 must be 0", s);
            return true;
        }
        st.step = 1;
        return false;
    }
    case 1: {
        if (time_us_32() - st.t0 < 5000u) return false;
        if (!bus()) {
            set(c, R_FAIL, "bus master: %s", bus_err);
            return true;
        }
        uint32_t v2 = counter0();
        uint32_t us = time_us_32() - st.t0;
        bm_out((uint8_t)(mp + 4), 0x00);
        // the YM3812: both timers reset and masked; timer 1 (80 us) from FFh started: C0h after it runs over
        ym(0x04, 0x60);
        ym(0x04, 0x80);
        uint8_t s1 = bm_in((uint8_t)(mp + 6)) & 0xE0;
        ym(0x02, 0xFF);
        ym(0x04, 0x21);
        busy_wait_us(200);
        uint8_t s2 = bm_in((uint8_t)(mp + 6)) & 0xE0;
        uint8_t irq = bm_in((uint8_t)(mp + 3)) & 0x01;
        ym(0x04, 0x60);
        ym(0x04, 0x80);
        bus_end();
        uint32_t hz = st.v1 > v2 ? (uint32_t)((uint64_t)(st.v1 - v2) * 1000000u / us) : 0;
        bool cnt_ok = hz > 50000u && hz < 62000u;
        if (!cnt_ok || s1 != 0x00 || s2 != 0xC0) {
            set(c, R_FAIL, "82C54 counter 0 %lu Hz (55930 expected), YM3812 status %02Xh then %02Xh (00h, C0h expected)",
                (unsigned long)hz, s1, s2);
            return true;
        }
        snprintf(c->text, sizeof(c->text), "82C54 counter 0 %lu Hz, YM3812 timer 1 ok%s", (unsigned long)hz,
                 irq ? ", IRQ in STATUS" : ", no IRQ in STATUS D0");
        // the voice of channel 0 (sustained, MULT 1), then the tune until the answer (tune_poll)
        if (bus()) {
            // modulator a little softer (TL 18h), both release rate 5: a short natural fade after key off
            static const uint8_t t[][2] = {{0x20, 0x21}, {0x40, 0x18}, {0x60, 0xF0}, {0x80, 0x05},
                                           {0x23, 0x21}, {0x43, 0x00}, {0x63, 0xF0}, {0x83, 0x05}};
            for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) ym(t[i][0], t[i][1]);
            bus_end();
        }
        tune_i = -1;
        tune_b0 = 0x14;
        ask(NULL, "MPH-1V: does a short tune (C E G C, G C) sound over and over (turn the volume up)?");
        st.step = 2;
        return false;
    }
    case 2: {
        int a = answered();
        if (a < 0) {
            tune_poll();
            return false;
        }
        if (bus()) {
            ym(0xB0, tune_b0);                              // key off, the pitch kept
            bus_end();
        }
        st.v2 = (uint32_t)a;
        ask(fire_pressed, "MPH-1V: press the fire button of the joystick on K4 (or 'bench no' if none is there)");
        st.step = 3;
        return false;
    }
    default: {
        int a = answered();
        if (a < 0) return false;
        bool fire = a == 1 && fire_pressed();
        char t[100];
        snprintf(t, sizeof(t), "%s", c->text);
        set(c, st.v2 ? R_OK : R_FAIL, "%s; tune %s; fire button %s", t, st.v2 ? "heard (user)" : "NOT heard (user)",
            fire ? "seen" : "not tested");
        return true;
    }
    }
}

// ---- DSM-1V: per channel the UART after a reset, sending (TBRE), optionally a loop TX-RX ----

static uint8_t dch[2];
static int n_dch;

static bool test_dsm(tcard_t *c) {
    int ch = st.step / 10, sub = st.step % 10;
    if (st.step == 0) {
        n_dch = 0;
        dch[n_dch++] = c->lo[0];
        if (c->hi[0] >= c->lo[0] + 7) dch[n_dch++] = (uint8_t)(c->lo[0] + 4);
    }
    if (ch >= n_dch) {
        if (c->r == R_NONE) {
            char t[sizeof(c->text)];
            snprintf(t, sizeof(t), "%s", c->text);
            set(c, R_OK, "%s", t);
        }
        return true;
    }
    uint8_t b = dch[ch];
    char name = (char)('A' + ch);
    if (sub == 0) {
        if (!bus()) {
            set(c, R_FAIL, "bus master: %s", bus_err);
            return true;
        }
        bm_out((uint8_t)(b + 3), 0x00);                     // UART reset (MR) ...
        (void)bm_mem_read(0x0000);                          // ... held until a memory read on the bus
        bm_out((uint8_t)(b + 1), 0x0D);                     // CRL: 8 bits, no parity, 1 stop bit
        (void)bm_in((uint8_t)(b + 2));
        uint8_t s0 = bm_in((uint8_t)(b + 1));
        bm_out((uint8_t)(b + 2), 0x55);
        busy_wait_us(20);
        uint32_t t0 = time_us_32();
        while (!(bm_in((uint8_t)(b + 1)) & 0x40) && time_us_32() - t0 < 3000u) {}    // the first into the shift register
        bm_out((uint8_t)(b + 2), 0x55);                     // the second waits for the first to go out
        t0 = time_us_32();
        uint8_t s1 = bm_in((uint8_t)(b + 1));
        while (!(bm_in((uint8_t)(b + 1)) & 0x40) && time_us_32() - t0 < 3000u) {}
        // A third one, timed from the end of the first to the end of the second: a whole character. Timed from
        // the write of the second, the part of the first already sent was missing (at 115200 Bd 63 us instead of
        // 87, ~158730 Bd; 2026-10-20).
        uint32_t t1 = time_us_32();
        bm_out((uint8_t)(b + 2), 0x55);
        while (!(bm_in((uint8_t)(b + 1)) & 0x40) && time_us_32() - t1 < 3000u) {}
        uint32_t us = time_us_32() - t1;
        bus_end();
        st.touched = true;
        size_t l = strlen(c->text);
        if ((s0 & 0x7F) != 0x7F) {
            set(c, R_FAIL, "channel %c: status %02Xh after a reset (7Fh expected)", name, s0);
            return true;
        }
        if (s1 & 0x40 || us >= 3000u) {
            set(c, R_FAIL, "channel %c: TBRE did not go away and back while sending (%lu us)", name, (unsigned long)us);
            return true;
        }
        uint32_t baud = us ? 10000000u / us : 0;            // one character of 10 bits
        snprintf(c->text + l, sizeof(c->text) - l, "%s%c: sends (a character %lu us, ~%lu Bd)", l ? "; " : "", name,
                 (unsigned long)us, (unsigned long)baud);
        ask(NULL, "DSM-1V channel %c: put a jumper TX-RX on its connector (or let the PC on it send back what it gets) "
            "and answer yes ('bench no' skips)", name);
        st.step = ch * 10 + 1;
        return false;
    }
    int a = answered();
    if (a < 0) return false;
    if (a == 1 && bus()) {
        (void)bm_in((uint8_t)(b + 2));
        bm_out((uint8_t)(b + 2), 0xA5);
        bus_end();
        // up to 100 ms for it to come back: a jumper gives it at once, a PC that sends back what it gets (a channel
        // wired to the PC, USB serial adapter) in a few ms
        uint8_t s = 0, d = 0, e = 0;
        uint32_t t0 = to_ms_since_boot(get_absolute_time());
        do {
            sleep_ms(2);
            if (bus()) {
                s = bm_in((uint8_t)(b + 1));
                bus_end();
            }
        } while (!(s & 0x80) && to_ms_since_boot(get_absolute_time()) - t0 < 100u);
        if (bus()) {
            s = bm_in((uint8_t)(b + 1));
            e = bm_in(b);
            d = bm_in((uint8_t)(b + 2));
            bus_end();
        }
        size_t l = strlen(c->text);
        bool ok = (s & 0x80) && d == 0xA5 && !(e & 0x0E);
        snprintf(c->text + l, sizeof(c->text) - l, ", loop %s", ok ? "ok" : "FAILED");
        if (!ok) {
            char t[sizeof(c->text)];
            snprintf(t, sizeof(t), "%s", c->text);
            set(c, R_FAIL, "%s (status %02Xh, byte %02Xh, errors %02Xh)", t, s, d, e & 0x0E);
            return true;
        }
    }
    st.step = (ch + 1) * 10;
    return false;
}

// ---- JPR-1V: a key of the keyboard, read by a little program of the Z80 (its ports do not answer a bus master) ----

static bool key_seen(void) {
    uint8_t f = 0;
    if (!sapimem_read(KEY_AT + 0x101, &f, 1) && f == 1) return true;
    return false;
}

static bool test_jpr(tcard_t *c) {
    if (st.step == 0) {
        static const uint8_t prog[] = {
            0xDB, 0x01,             // IN A,(01h)
            0x0F,                   // RRCA          STROBE (bit 0) active 0
            0x38, 0xFB,             // JR C,-5
            0xDB, 0x02,             // IN A,(02h)    the key, inverted
            0x2F,                   // CPL
            0x32, 0x00, 0x81,       // LD (8100h),A
            0x3E, 0x01,             // LD A,1
            0x32, 0x01, 0x81,       // LD (8101h),A
            0xF3, 0x76,             // DI; HALT
        };
        uint8_t z[2] = {0, 0};
        const char *e = sapimem_write(KEY_AT + 0x100, z, 2);
        if (!e) e = sapimem_write(KEY_AT, prog, sizeof(prog));
        if (!e) e = sapimem_go(KEY_AT);
        st.touched = true;
        if (e) {
            set(c, R_FAIL, "the keyboard program: %s", e);
            return true;
        }
        ask(key_seen, "JPR-1V: press a key on the keyboard of SAPI");
        st.step = 1;
        return false;
    }
    int a = answered();
    if (a < 0) return false;
    uint8_t k[2] = {0, 0};
    sapimem_read(KEY_AT + 0x100, k, 2);
    if (k[1] == 1) set(c, R_OK, "the keyboard: key %02Xh ('%c')", k[0], k[0] >= 0x20 && k[0] < 0x7F ? k[0] : '.');
    else set(c, R_SKIP, "no key within %u s", ASK_TIMEOUT_MS / 1000u);
    // the Z80 back in DI; HALT for the next cards
    static const uint8_t halt[] = {0xF3, 0x76};
    if (!sapimem_write(HALT_AT, halt, 2)) sapimem_go(HALT_AT);
    return true;
}

static bool test_card(tcard_t *c) {
    switch (c->kind) {
    case K_RAM: return test_ram(c);
    case K_AND: return test_and(c);
    case K_CGA: return test_cga(c);
    case K_ZRMD: return test_zrmd(c);
    case K_MPH: return test_mph(c);
    case K_DSM: return test_dsm(c);
    case K_JPR: return test_jpr(c);
    default:
        set(c, R_SKIP, "no test for this card");
        return true;
    }
}

#endif

// ---- the job ----

const char *benchtest_start(const char *which) {
#if !defined(DPI_BOARD_DPI1)
    (void)which;
    return "only on the DPI-1 (it needs the memory of SAPI: the Z80 is stopped by a program and NMI)";
#else
    if (benchtest_running()) return "a bench test runs: 'bench stop' first";
    if (!dpi_bus_sapi_running()) return "SAPI is off";
    if (debug_active()) return "the debugger has the program (stopped or breakpoints): 'debug go', 'debug clear all'";
    if (zrdhw_running()) return "a RAM disk job runs ('ramdisk')";
    if (dpi_config.dram) return "[bus] dram=1: the Z80 refreshes the DRAM, it must not stop";
    bench_card_t b[16];
    int n = cards_bench_read(b, 16);
    n_cards = 0;
    for (int i = 0; i < n && n_cards < MAX_CARDS; i++) {
        if (which && which[0] && strcasecmp(which, "all") && strcasecmp(which, b[i].name)) continue;
        int j;
        for (j = 0; j < n_cards && strcasecmp(card[j].name, b[i].name); j++) {}
        if (j == n_cards) {
            memset(&card[j], 0, sizeof(card[j]));
            snprintf(card[j].name, sizeof(card[j].name), "%s", b[i].name);
            card[j].kind = kind_of(b[i].name);
            n_cards++;
        }
        if (b[i].key == 0) card[j].nr += ranges(b[i].ports, card[j].lo + card[j].nr, card[j].hi + card[j].nr, 4 - card[j].nr);
    }
    if (!n_cards) return which && which[0] ? "no such card in [bench]" : "no cards in [bench]";
    memset(&st, 0, sizeof(st));
    st.s = S_CONFIRM;
    st.started_ms = to_ms_since_boot(get_absolute_time());
    char list[120] = "";
    for (int i = 0; i < n_cards; i++) {
        snprintf(list + strlen(list), sizeof(list) - strlen(list), "%s%s", i ? ", " : "", card[i].name);
    }
    ask(NULL, "test %s? SAPI stops, its memory (CP/M, programs) is overwritten, ZRMD-1 is saved to " BACKUP " and "
              "loaded back, SAPI is reset at the end", list);
    return NULL;
#endif
}

void benchtest_stop(void) {
    if (!benchtest_running()) {
        printf("bench test: none runs\n");
        return;
    }
    if (zrdhw_running()) zrdhw_command("zrdhw", (char *)"stop", NULL, NULL);
    st.q[0] = 0;
    for (int i = 0; i < n_cards; i++) {
        if (card[i].r == R_NONE) {
            card[i].r = R_SKIP;
            snprintf(card[i].text, sizeof(card[i].text), "stopped ('bench stop')");
        }
    }
    if (st.touched) sapi_reset_pulse();
    config_log("bench test: stopped%s", st.touched ? ", SAPI reset" : "");
    st.s = S_DONE;
}

void benchtest_poll(void) {
#if defined(DPI_BOARD_DPI1)
    switch (st.s) {
    case S_CONFIRM: {
        int a = answered();
        if (a < 0) return;
        if (!a) {
            st.s = S_IDLE;
            n_cards = 0;
            printf("\nbench test: not started\n");
            return;
        }
        config_log("bench test: started");
        st.s = S_HALT;
        return;
    }
    case S_HALT: {                                          // the Z80 into DI; HALT at 0040h, by NMI
        static const uint8_t halt[] = {0xF3, 0x76};
        const char *e = sapimem_write(HALT_AT, halt, 2);
        if (!e) e = sapimem_go(HALT_AT);
        st.touched = true;
        if (e) {
            printf("\nbench test: the Z80 could not be stopped (%s)\n", e);
            for (int i = 0; i < n_cards; i++) set(&card[i], R_SKIP, "the Z80 could not be stopped: %s", e);
            sapi_reset_pulse();
            st.s = S_DONE;
            return;
        }
        st.s = S_CARDS;
        st.c = 0;
        st.step = 0;
        return;
    }
    case S_CARDS: {
        if (st.c >= n_cards) {
            int bad = 0;
            for (int i = 0; i < n_cards; i++) bad += card[i].r == R_FAIL;
            if (st.touched) sapi_reset_pulse();
            uint32_t s = (to_ms_since_boot(get_absolute_time()) - st.started_ms) / 1000u;
            printf("\nbench test: done in %lu s, %d of %d cards failed; SAPI reset ('bench' shows the results)\n",
                   (unsigned long)s, bad, n_cards);
            config_log("bench test: done in %lu s, %d of %d failed, SAPI reset", (unsigned long)s, bad, n_cards);
            st.s = S_DONE;
            return;
        }
        bus_err = NULL;
        if (test_card(&card[st.c])) {
            st.c++;
            st.step = 0;
            st.pass = 0;
        }
        return;
    }
    default:
        return;
    }
#endif
}

void benchtest_print(void) {
    if (st.s == S_IDLE && !n_cards) return;
    static const char *const word[] = {"waits", "ok", "FAILED", "skipped"};
    sh_head("bench test", st.s == S_CONFIRM ? "asks before it starts" : st.s == S_DONE ? "done, SAPI reset"
                                                                                     : "running (bus master)");
    if (st.q[0]) sh_line("question", "%s%s%s  ('bench yes' / 'bench no')", sh_red(), st.q, sh_off());
    for (int i = 0; i < n_cards; i++) {
        tcard_t *c = &card[i];
        const char *on = c->r == R_OK ? sh_green() : c->r == R_FAIL ? sh_red() : "";
        bool now = benchtest_running() && st.s == S_CARDS && i == st.c;
        sh_line(c->name, "%s%s%s%s%s", on, now ? "testing" : word[c->r], on[0] ? sh_off() : "",
                c->text[0] ? ": " : "", c->text);
    }
}
