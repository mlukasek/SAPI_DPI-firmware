// The light debugger, see debug.h

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "debug.h"

#if defined(DPI_BOARD_DPI1)

#include "dbgstub.h"
#include "dpi_bus.h"
#include "sapimem.h"
#include "benchtest.h"
#include "shell.h"

#define BORROW (DBG_STK - DBG_AT)               // 0066h-00D1h
#define VARS DBG_SSP                            // SSP, R, STATE, CMD, then the registers up to DBG_STK
#define NREG 11                                 // words below DBG_STK: AF BC DE HL IX IY AF' BC' DE' HL' (I, flags)

static bool stopped;
static uint8_t saved[BORROW];                   // what the program had in 0066h-00D1h
static uint8_t block[DBG_STK - VARS];           // SSP .. the registers, as read at the stop
static uint16_t pc;
static const char *warn;

static const char *const names[NREG] = {"AF", "BC", "DE", "HL", "IX", "IY", "AF'", "BC'", "DE'", "HL'", "I"};

bool debug_stopped(void) {
    return stopped;
}

bool debug_borrowed(uint16_t addr, uint32_t n) {
    return stopped && addr < DBG_STK && (uint32_t)addr + n > DBG_AT;
}

void debug_overlay(uint16_t addr, uint8_t *d, uint32_t n) {
    if (!debug_borrowed(addr, n)) return;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t a = addr + i;
        if (a >= DBG_AT && a < DBG_STK) d[i] = saved[a - DBG_AT];
    }
}

void debug_write_through(uint16_t addr, const uint8_t *d, uint32_t n) {
    if (!debug_borrowed(addr, n)) return;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t a = addr + i;
        if (a >= DBG_AT && a < DBG_STK) saved[a - DBG_AT] = d[i];
    }
}

static uint16_t word(const uint8_t *p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint16_t ssp(void) {                     // SP after the NMI pushed PC
    return word(block);
}

static uint16_t prog_sp(void) {                 // SP of the program (before the NMI)
    return (uint16_t)(ssp() + 2);
}

static const uint8_t *reg_at(int i) {           // register i in the block (as pushed: below DBG_STK)
    return block + (DBG_STK - 2 * (i + 1) - VARS);
}

// read the variables and the registers of the handler, and PC at SSP
static const char *read_state(void) {
    const char *e = sapimem_read(VARS, block, sizeof(block));
    if (!e) {
        uint8_t p[2];
        uint16_t s = ssp();
        if (s >= DBG_AT && s < DBG_STK) {       // the stack of the program is in the borrowed bytes
            p[0] = saved[s - DBG_AT];
            p[1] = s + 1 < DBG_STK ? saved[s + 1 - DBG_AT] : 0;
        } else {
            e = sapimem_read(s, p, 2);
        }
        pc = word(p);
    }
    return e;
}

const char *debug_stop(void) {
    if (stopped) return "already stopped ('debug go' to go on)";
    if (!dpi_bus_sapi_running()) return "SAPI is off";
    if (benchtest_running()) return "a bench test runs";
    static uint8_t img[BORROW];
    const char *e = sapimem_read(DBG_AT, saved, BORROW);
    if (e) return e;
    memset(img, 0, sizeof(img));                // STATE and CMD 0
    memcpy(img, dbgstub, sizeof(dbgstub));
    if ((e = sapimem_write(DBG_AT, img, BORROW)) != NULL) {
        sapimem_write(DBG_AT, saved, BORROW);
        return e;
    }
    stopped = true;                             // from here the borrowed bytes are the handler's
    if (!dpi_bus_nmi()) {
        stopped = false;
        sapimem_write(DBG_AT, saved, BORROW);
        return "no NMI on this card";
    }
    uint8_t st = 0;
    for (int i = 0; i < 60 && st != 1; i++) {   // the handler takes ~30 us; up to 300 ms
        sleep_ms(5);
        if (sapimem_read(DBG_STATE, &st, 1)) st = 0;
    }
    if (st != 1) {
        stopped = false;
        sapimem_write(DBG_AT, saved, BORROW);
        return "the Z80 did not stop (no NMI taken? its stack in 0066h-00D1h?); page 0 put back";
    }
    warn = NULL;
    if ((e = read_state()) != NULL) return e;
    if (ssp() >= DBG_AT && ssp() < DBG_STK + 2) warn = "the stack of the program is in 0066h-00D3h: going on may fail";
    return NULL;
}

const char *debug_go(void) {
    if (!stopped) return "not stopped";
    uint8_t one = 1, st = 0;
    const char *e = sapimem_write(DBG_CMD, &one, 1);
    if (e) return e;
    for (int i = 0; i < 40 && st != 2; i++) {
        sleep_ms(2);
        if (sapimem_read(DBG_STATE, &st, 1)) st = 0;
    }
    if (st != 2) return "the handler did not go on (page 0 is still the handler's; 'debug go' again)";
    busy_wait_us(200);                          // its last instructions (POP AF, LD SP, RETN) run from page 0
    stopped = false;
    if ((e = sapimem_write(DBG_AT, saved, BORROW)) != NULL) return e;
    return NULL;
}

// 8-bit registers: the high (A, B, D, H) or low (F, C, E, L) byte of a pair
static int find(const char *r, bool *hi, bool *lo) {
    static const char *const one = "AFBCDEHL";
    *hi = *lo = false;
    for (int i = 0; i < NREG; i++) {
        if (!strcasecmp(r, names[i])) return i;
    }
    if (strlen(r) == 1) {
        const char *p = strchr(one, r[0] & ~0x20);
        if (p) {
            int k = (int)(p - one);
            *hi = !(k & 1);
            *lo = (k & 1);
            return k / 2;
        }
    }
    return -1;
}

const char *debug_set(const char *reg, uint32_t v) {
    if (!stopped) return "not stopped ('debug stop' first)";
    uint8_t w[2] = {(uint8_t)v, (uint8_t)(v >> 8)};
    if (!strcasecmp(reg, "PC")) {
        uint16_t s = ssp();
        if (s >= DBG_AT && s < DBG_STK) return "the stack of the program is in the borrowed bytes";
        const char *e = sapimem_write(s, w, 2);
        if (!e) pc = (uint16_t)v;
        return e;
    }
    if (!strcasecmp(reg, "SP")) {               // the program's SP; the return address moves with it, 2 below
        uint16_t to = (uint16_t)(v - 2);
        uint8_t p[2] = {(uint8_t)pc, (uint8_t)(pc >> 8)}, s[2] = {(uint8_t)to, (uint8_t)(to >> 8)};
        if (to >= DBG_AT - 1 && to < DBG_STK) return "not in 0067h-00D3h (the handler is there)";
        const char *e = sapimem_write(to, p, 2);
        if (!e) e = sapimem_write(DBG_SSP, s, 2);
        if (!e) memcpy(block, s, 2);
        return e;
    }
    bool hi, lo;
    int i = find(reg, &hi, &lo);
    if (i < 0 || (i == NREG - 1 && lo)) return "registers: AF BC DE HL IX IY AF' BC' DE' HL' A F B C D E H L I PC SP";
    uint16_t at = (uint16_t)(DBG_STK - 2 * (i + 1));
    uint8_t *p = (uint8_t *)reg_at(i);
    if (i == NREG - 1) {                        // I: the high byte of the last word
        p[1] = (uint8_t)v;
        return sapimem_write((uint16_t)(at + 1), &p[1], 1);
    }
    if (hi) p[1] = (uint8_t)v;
    else if (lo) p[0] = (uint8_t)v;
    else memcpy(p, w, 2);
    return sapimem_write(at, p, 2);
}

static void flags(char *out, uint8_t f) {
    static const char n[] = "SZ5H3PNC";
    for (int b = 0; b < 8; b++) out[b] = (f >> (7 - b)) & 1 ? n[b] : '-';
    out[8] = 0;
}

void debug_print(void) {
    if (!stopped) {
        sh_line("debug", "the program runs ('debug stop' stops it by NMI)");
        return;
    }
    uint8_t ia_f = reg_at(NREG - 1)[0], i = reg_at(NREG - 1)[1];
    char f[9], f2[9];
    flags(f, reg_at(0)[0]);
    flags(f2, reg_at(6)[0]);
    sh_line("stopped", "at PC %04Xh, SP %04Xh; interrupts %s", pc, prog_sp(), ia_f & 0x04 ? "on (IFF2)" : "off");
    sh_line("main", "AF %04X  BC %04X  DE %04X  HL %04X   flags %s", word(reg_at(0)), word(reg_at(1)),
            word(reg_at(2)), word(reg_at(3)), f);
    sh_line("index", "IX %04X  IY %04X  I %02X  R %02X", word(reg_at(4)), word(reg_at(5)), i, block[DBG_RREG - VARS]);
    sh_line("alternate", "AF' %04X  BC' %04X  DE' %04X  HL' %04X   flags %s", word(reg_at(6)), word(reg_at(7)),
            word(reg_at(8)), word(reg_at(9)), f2);
    uint8_t code[8], stk[16];
    if (!sapimem_read(pc, code, sizeof(code))) {
        debug_overlay(pc, code, sizeof(code));
        sh_line("at PC", "%02X %02X %02X %02X %02X %02X %02X %02X", code[0], code[1], code[2], code[3], code[4],
                code[5], code[6], code[7]);
    }
    uint16_t s = prog_sp();                     // above the return address the NMI pushed
    if (!sapimem_read(s, stk, sizeof(stk))) {
        debug_overlay(s, stk, sizeof(stk));
        sh_line("stack", "%04X %04X %04X %04X %04X %04X %04X %04X (from %04Xh)", word(stk), word(stk + 2),
                word(stk + 4), word(stk + 6), word(stk + 8), word(stk + 10), word(stk + 12), word(stk + 14), s);
    }
    if (warn) sh_line("note", "%s", warn);
}

size_t debug_json(char *buf, size_t size) {
    if (!stopped) return (size_t)snprintf(buf, size, "{\"stopped\":false}");
    int n = snprintf(buf, size, "{\"stopped\":true,\"pc\":\"%04X\",\"sp\":\"%04X\",\"iff2\":%d,\"r\":\"%02X\","
                     "\"i\":\"%02X\",\"regs\":{", pc, prog_sp(), reg_at(NREG - 1)[0] & 0x04 ? 1 : 0,
                     block[DBG_RREG - VARS], reg_at(NREG - 1)[1]);
    for (int i = 0; i < NREG - 1; i++) {
        n += snprintf(buf + n, size - (size_t)n, "%s\"%s\":\"%04X\"", i ? "," : "", names[i], word(reg_at(i)));
    }
    n += snprintf(buf + n, size - (size_t)n, "},\"warn\":\"%s\"}", warn ? warn : "");
    return (size_t)n;
}

#else   // DPI-1L: no memory cycles

bool debug_stopped(void) { return false; }
const char *debug_stop(void) { return "only on the DPI-1"; }
const char *debug_go(void) { return "only on the DPI-1"; }
const char *debug_set(const char *reg, uint32_t value) { (void)reg, (void)value; return "only on the DPI-1"; }
void debug_print(void) {}
size_t debug_json(char *buf, size_t size) { return (size_t)snprintf(buf, size, "{\"stopped\":false,\"error\":\"only on the DPI-1\"}"); }
void debug_overlay(uint16_t addr, uint8_t *d, uint32_t n) { (void)addr, (void)d, (void)n; }
void debug_write_through(uint16_t addr, const uint8_t *d, uint32_t n) { (void)addr, (void)d, (void)n; }
bool debug_borrowed(uint16_t addr, uint32_t n) { (void)addr, (void)n; return false; }

#endif
