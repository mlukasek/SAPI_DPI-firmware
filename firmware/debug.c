// The light debugger, see debug.h

#include <stdio.h>
#include <stdlib.h>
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
#include "sniffer.h"
#include "z80next.h"
#include "cards.h"

#define BORROW (DBG_STK - DBG_AT)               // 0066h-00D1h
#define VARS DBG_SSP                            // SSP, R, STATE, CMD, then the registers up to DBG_STK
#define NREG 11                                 // words below DBG_STK: AF BC DE HL IX IY AF' BC' DE' HL' (I, flags)

// Breakpoints (stage 2): RST 30h (F7h) in place of the first byte of the instruction. RST 30h goes to 0030h, where
// the DPI keeps this while breakpoints are set (what the program had there is kept, as at 0066h):
//   0030h  LD (0036h),SP     the Z80 says where it is (SP after RST pushed the address of the breakpoint + 1)
//   0034h  JR $              and waits
// debug_poll sees 0036h change and stops the Z80 by NMI as 'debug stop' does; then PC is the breakpoint and the
// return address of RST 30h is taken off the stack. A step: a temporary breakpoint where the instruction goes
// (z80next.c), the one at PC out meanwhile.
#define VEC 0x0030
#define VEC_N 8
#define MARK 0x0036
#define NBP 8                                   // set by the user; and two more for steps
#define F_USER 1
#define F_TEMP 2                                // the instruction of a breakpoint alone, before the program goes on
#define F_RUN 4                                 // where a step, 'over' or 'to' ends: kept over the passes that do not stop
#define STEP_MS 300                             // a step waits this long, then debug_poll takes it over

// what a stop was (after_stop): a real one, a breakpoint whose condition did not hold (go on), a F_TEMP step
enum { STOP_REAL, STOP_SKIP, STOP_INTERNAL };

// the condition of a breakpoint (stage 3): a register or a byte of memory against a value
enum { C_NONE, C_REG16, C_REG8, C_I, C_SP, C_MEM, C_MEMREG };
enum { OP_EQ, OP_NE, OP_LT, OP_GT, OP_LE, OP_GE };

typedef struct {
    uint8_t what, idx, op;
    bool hi;                                    // C_REG8: the high byte of the pair idx
    uint16_t addr, value;                       // C_MEM: the address
    char text[24];                              // as given, for the lists
} cond_t;

typedef struct {
    uint16_t addr;
    uint8_t orig;                               // the byte of the program
    uint8_t flags;
    bool in;                                    // F7h is in the memory
    cond_t cond;
    uint32_t every, hits;                       // every n-th pass with the condition true; passes so far
} bp_t;

static const uint8_t spinner[VEC_N] = {0xED, 0x73, 0x36, 0x00, 0x18, 0xFE, 0x00, 0x00};

static bool stopped;
static uint8_t saved[BORROW];                   // what the program had in 0066h-00D1h
static uint8_t block[DBG_STK - VARS];           // SSP .. the registers, as read at the stop
static uint16_t pc;
static const char *warn;
static const char *why = "";                    // stopped by: "stop", "breakpoint", "step"

static bp_t bp[NBP + 2];
static int nbp;
static bool armed;                              // the spinner is at 0030h
static uint8_t vec_saved[VEC_N];                // what the program had there
static bool lifted, stepping;                   // the breakpoint at PC out while its instruction runs; a step runs
static uint16_t lifted_at;
static const char *run_why = "step";            // what the F_RUN breakpoint is: "step", "over", "loop", "run to"
static int last_stop = STOP_REAL;
static bool orphan, stub_left;                  // SAPI reset or off: ours goes back once it runs again (debug_poll)
static absolute_time_t orphan_at;

static void put_back(void);

static const char *const names[NREG] = {"AF", "BC", "DE", "HL", "IX", "IY", "AF'", "BC'", "DE'", "HL'", "I"};

bool debug_stopped(void) {
    return stopped;
}

bool debug_active(void) {
    return stopped || nbp > 0;
}

static bool in_stub(uint32_t a) {
    return stopped && a >= DBG_AT && a < DBG_STK;
}

static bool in_vec(uint32_t a) {
    return armed && a >= VEC && a < VEC + VEC_N;
}

static int find_bp(uint32_t a) {
    for (int i = 0; i < nbp; i++) {
        if (bp[i].addr == a) return i;
    }
    return -1;
}

bool debug_borrowed(uint16_t addr, uint32_t n) {
    uint32_t end = (uint32_t)addr + n;
    if (stopped && addr < DBG_STK && end > DBG_AT) return true;
    if (armed && addr < VEC + VEC_N && end > VEC) return true;
    for (int i = 0; i < nbp; i++) {
        if (bp[i].in && bp[i].addr >= addr && bp[i].addr < end) return true;
    }
    return false;
}

// what the program has there: its bytes in place of the handler, the spinner and F7h (if they are still there:
// a program loaded over a breakpoint shows itself)
void debug_overlay(uint16_t addr, uint8_t *d, uint32_t n) {
    if (!debug_borrowed(addr, n)) return;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t a = addr + i;
        if (in_stub(a)) {
            d[i] = saved[a - DBG_AT];
        } else if (in_vec(a)) {
            if (a >= MARK || d[i] == spinner[a - VEC]) d[i] = vec_saved[a - VEC];
        } else {
            int k = find_bp(a);
            if (k >= 0 && bp[k].in && d[i] == 0xF7) d[i] = bp[k].orig;
        }
    }
}

void debug_write_through(uint16_t addr, const uint8_t *d, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        uint32_t a = addr + i;
        if (in_stub(a)) {
            saved[a - DBG_AT] = d[i];
        } else if (in_vec(a)) {
            vec_saved[a - VEC] = d[i];
        } else {
            int k = find_bp(a);
            if (k >= 0 && bp[k].in) bp[k].orig = d[i];
        }
    }
}

// the memory of the program (the borrowed bytes from their copies)
static const char *read_prog(uint16_t a, uint8_t *d, uint32_t n) {
    const char *e = sapimem_read(a, d, n);
    if (!e) debug_overlay(a, d, n);
    return e;
}

static const char *write_prog(uint16_t a, const uint8_t *d, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        uint16_t x = (uint16_t)(a + i);
        if (debug_borrowed(x, 1)) {
            debug_write_through(x, d + i, 1);
        } else {
            const char *e = sapimem_write(x, d + i, 1);
            if (e) return e;
        }
    }
    return NULL;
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

static uint8_t *reg_at(int i) {                 // register i in the block (as pushed: below DBG_STK)
    return block + (DBG_STK - 2 * (i + 1) - VARS);
}

// ---- conditions of breakpoints (stage 3) ----

static int find(const char *r, bool *hi, bool *lo);

// "A=03", "HL>=2000", "(HL)<>FF", "(9000)=00", "SP<9000": NULL or why not
static const char *parse_cond(const char *s, cond_t *c) {
    static const char *const ops[] = {"==", "!=", "<>", "<=", ">=", "=", "<", ">"};
    static const uint8_t opv[] = {OP_EQ, OP_NE, OP_NE, OP_LE, OP_GE, OP_EQ, OP_LT, OP_GT};
    char lhs[12];
    size_t n = strcspn(s, "=!<>");
    if (!n || n >= sizeof(lhs) || !s[n]) return "a condition is like A=03, HL>=2000, (HL)<>FF, (9000)=00";
    memcpy(lhs, s, n);
    lhs[n] = 0;
    const char *v = NULL;
    for (unsigned k = 0; k < sizeof(ops) / sizeof(ops[0]) && !v; k++) {
        size_t m = strlen(ops[k]);
        if (!strncmp(s + n, ops[k], m)) {
            c->op = opv[k];
            v = s + n + m;
        }
    }
    char *end;
    unsigned long val = v ? strtoul(v, &end, 16) : 0;
    if (!v || !*v || *end || val > 0xFFFF) return "the value after the comparison is hex (up to FFFF)";
    c->value = (uint16_t)val;
    bool hi, lo;
    if (lhs[0] == '(' && lhs[n - 1] == ')') {
        lhs[n - 1] = 0;
        const char *in = lhs + 1;
        if (!strcasecmp(in, "HL") || !strcasecmp(in, "IX") || !strcasecmp(in, "IY")) {
            c->what = C_MEMREG;
            c->idx = (uint8_t)find(in, &hi, &lo);
        } else {
            unsigned long a = strtoul(in, &end, 16);
            if (!*in || *end || a > 0xFFFF) return "in brackets: HL, IX, IY or a hex address";
            c->what = C_MEM;
            c->addr = (uint16_t)a;
        }
    } else if (!strcasecmp(lhs, "SP")) {
        c->what = C_SP;
    } else {
        int i = find(lhs, &hi, &lo);
        if (i < 0) return "registers: AF BC DE HL IX IY AF' BC' DE' HL' A F B C D E H L I SP";
        c->idx = (uint8_t)i;
        c->hi = hi;
        c->what = i == NREG - 1 ? C_I : (hi || lo) ? C_REG8 : C_REG16;
    }
    snprintf(c->text, sizeof(c->text), "%s", s);
    return NULL;
}

// the condition with the registers of the stopped program
static bool cond_true(const cond_t *c) {
    uint8_t b = 0;
    uint32_t v;
    switch (c->what) {
    case C_NONE: return true;
    case C_REG16: v = word(reg_at(c->idx)); break;
    case C_REG8: v = reg_at(c->idx)[c->hi ? 1 : 0]; break;
    case C_I: v = reg_at(NREG - 1)[1]; break;
    case C_SP: v = prog_sp(); break;
    case C_MEM: read_prog(c->addr, &b, 1); v = b; break;
    default: read_prog(word(reg_at(c->idx)), &b, 1); v = b; break;
    }
    switch (c->op) {
    case OP_EQ: return v == c->value;
    case OP_NE: return v != c->value;
    case OP_LT: return v < c->value;
    case OP_GT: return v > c->value;
    case OP_LE: return v <= c->value;
    default: return v >= c->value;
    }
}

// a user breakpoint reached: does it stop (its condition, every n-th)?
static bool bp_stops(int k) {
    if (!cond_true(&bp[k].cond)) return false;
    bp[k].hits++;
    return bp[k].every < 2 || bp[k].hits % bp[k].every == 0;
}

// ---- breakpoints in the memory ----

static const char *put(int i) {                 // F7h in
    uint8_t f7 = 0xF7, back = 0;
    const char *e = sapimem_write(bp[i].addr, &f7, 1);
    if (!e) e = sapimem_read(bp[i].addr, &back, 1);
    if (!e && back != 0xF7) e = "no RAM there (ROM?)";
    bp[i].in = !e;
    return e;
}

static void take(int i) {                       // the byte of the program back, if F7h is still there
    uint8_t b;
    if (bp[i].in && !sapimem_read(bp[i].addr, &b, 1) && b == 0xF7) sapimem_write(bp[i].addr, &bp[i].orig, 1);
    bp[i].in = false;
}

// the spinner at 0030h while there are breakpoints (in before the first F7h, out after the last)
static const char *arm(bool on) {
    if (on == armed) return NULL;
    uint8_t back[VEC_N];
    if (on) {
        const char *e = sapimem_read(VEC, vec_saved, VEC_N);
        if (!e) e = sapimem_write(VEC, spinner, VEC_N);
        if (!e) e = sapimem_read(VEC, back, VEC_N);
        if (!e && memcmp(back, spinner, VEC_N)) e = "no RAM at 0030h (ROM?): breakpoints need RST 30h there";
        if (e) {
            sapimem_write(VEC, vec_saved, VEC_N);
            return e;
        }
        armed = true;
    } else {
        if (!sapimem_read(VEC, back, VEC_N) && !memcmp(back, spinner, MARK - VEC)) {
            sapimem_write(VEC, vec_saved, VEC_N);
        }
        armed = false;
    }
    return NULL;
}

static const char *bp_add(uint16_t a, uint8_t flag) {
    if (a >= VEC && a < VEC + VEC_N) return "0030h-0037h is the debugger's (RST 30h)";
    if (a >= DBG_AT && a < DBG_STK) return "0066h-00D1h is the debugger's (NMI)";
    int i = find_bp(a);
    if (i >= 0) {
        bp[i].flags |= flag;
        return bp[i].in || (lifted && lifted_at == a) ? NULL : put(i);
    }
    int users = 0;
    for (int k = 0; k < nbp; k++) users += bp[k].flags & F_USER;
    if (nbp >= NBP + 2 || (flag == F_USER && users >= NBP)) return "at most 8 breakpoints";
    const char *e = arm(true);
    uint8_t o = 0;
    if (!e) e = sapimem_read(a, &o, 1);
    if (!e) {
        bp[nbp] = (bp_t){a, o, flag, false};
        e = put(nbp);
        if (!e) nbp++;
    }
    if (e) arm(nbp > 0);
    return e;
}

static void bp_drop(int i, uint8_t flag) {
    bp[i].flags &= (uint8_t)~flag;
    if (bp[i].flags) return;
    take(i);
    if (lifted && lifted_at == bp[i].addr) lifted = false;
    memmove(&bp[i], &bp[i + 1], (size_t)(nbp - i - 1) * sizeof(bp_t));
    nbp--;
}

// ---- stop and go ----

// read the variables and the registers of the handler, and PC at SSP
static const char *read_state(void) {
    const char *e = sapimem_read(VARS, block, sizeof(block));
    if (!e) {
        uint8_t p[2];
        e = read_prog(ssp(), p, 2);
        pc = word(p);
    }
    return e;
}

// the NMI into the handler; the Z80 waits there
static const char *halt(void) {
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
    // /INT1 low until the handler waits, then RETN at 0066h and /INT1 back high: an NMI from the rising edge (or any
    // later one) goes straight back into its WAIT (tests/z80/dbgstub.asm; 2026-10-23 one came at 006Ah)
    if (!dpi_bus_nmi_hold(true)) {
        stopped = false;
        sapimem_write(DBG_AT, saved, BORROW);
        return "no NMI on this card";
    }
    uint8_t st = 0;
    for (int i = 0; i < 60 && st != 1; i++) {   // the handler takes ~30 us; up to 300 ms
        dpi_serve_ms(5);
        if (sapimem_read(DBG_STATE, &st, 1)) st = 0;
    }
    static const uint8_t retn[2] = {0xED, 0x45};
    if (st == 1) sapimem_write(DBG_AT, retn, 2);
    dpi_bus_nmi_hold(false);
    if (st != 1) {
        stopped = false;
        sapimem_write(DBG_AT, saved, BORROW);
        return "the Z80 did not stop (no NMI taken? its stack in 0066h-00D1h?); page 0 put back";
    }
    warn = NULL;
    if ((e = read_state()) != NULL) return e;
    if (pc >= DBG_AT && pc < DBG_AT + sizeof(dbgstub)) warn = "PC in the handler (an NMI twice?): the registers may be wrong";
    if (ssp() >= DBG_AT && ssp() < DBG_STK + 2) warn = "the stack of the program is in 0066h-00D3h: going on may fail";
    return NULL;
}

// the handler goes on (RETN), page 0 back to the program
static const char *resume(void) {
    uint8_t one = 1, st = 0, ei = (reg_at(NREG - 1)[0] & 0x04) ? 0xFB : 0x00;    // P/V of LD A,I: IFF2
    const char *e = sapimem_write(DBG_EIOP, &ei, 1);
    if (!e) e = sapimem_write(DBG_CMD, &one, 1);
    if (e) return e;
    for (int i = 0; i < 40 && st != 2; i++) {
        dpi_serve_ms(2);
        if (sapimem_read(DBG_STATE, &st, 1)) st = 0;
    }
    if (st != 2) return "the handler did not go on (page 0 is still the handler's; 'debug go' again)";
    busy_wait_us(200);                          // its last instructions (POP AF, LD SP, RETN) run from page 0
    stopped = false;
    return sapimem_write(DBG_AT, saved, BORROW);
}

// after the NMI: was the Z80 at a breakpoint (in the spinner)? Then PC is the breakpoint and the return address of
// RST 30h goes off the stack (the one of the NMI takes its place). The F_TEMP breakpoints out, the lifted one in;
// the F_RUN ones out on a real stop only. STOP_SKIP: a breakpoint whose condition did not hold (the caller goes on),
// STOP_INTERNAL: the instruction of a breakpoint stepped alone (debug_go goes on).
static int after_stop(void) {
    int kind = STOP_REAL;
    why = "stop";
    if (armed && (pc == VEC || pc == VEC + 4)) {
        uint8_t p[2], z[2] = {0, 0};
        if (!read_prog(prog_sp(), p, 2)) {
            uint16_t a = (uint16_t)(word(p) - 1), s = (uint16_t)(ssp() + 2);
            uint8_t w[2] = {(uint8_t)a, (uint8_t)(a >> 8)}, sw[2] = {(uint8_t)s, (uint8_t)(s >> 8)};
            if (!write_prog(s, w, 2) && !sapimem_write(DBG_SSP, sw, 2)) {
                memcpy(block, sw, 2);
                pc = a;
                int k = find_bp(a);
                if (k < 0) {
                    why = "RST 30h, not a breakpoint";
                } else if (bp[k].flags & F_RUN) {
                    why = (bp[k].flags & F_USER) ? "breakpoint" : run_why;
                } else if (bp[k].flags & F_USER) {
                    why = "breakpoint";
                    if (!bp_stops(k)) kind = STOP_SKIP;
                } else {
                    why = "step";
                    kind = STOP_INTERNAL;
                }
            }
        }
        sapimem_write(MARK, z, 2);
    }
    for (int i = nbp - 1; i >= 0; i--) {
        if (bp[i].flags & F_TEMP) bp_drop(i, F_TEMP);
        else if (kind == STOP_REAL && (bp[i].flags & F_RUN)) bp_drop(i, F_RUN);
    }
    if (lifted) {
        lifted = false;
        int i = find_bp(lifted_at);
        if (i >= 0 && !bp[i].in) put(i);
    }
    stepping = false;
    for (int i = 0; i < nbp; i++) stepping |= (bp[i].flags & F_RUN) != 0;
    arm(nbp > 0);
    last_stop = kind;
    return kind;
}

static bool marked(void) {                      // the spinner wrote SP: a breakpoint
    uint8_t m[2];
    return !sapimem_read(MARK, m, 2) && (m[0] | m[1]);
}

#define ORPHAN "SAPI was reset: the debugger puts its bytes back in a moment"

const char *debug_stop(void) {
    if (stopped) return "already stopped ('debug go' to go on)";
    if (orphan) return ORPHAN;
    if (!dpi_bus_sapi_running()) return "SAPI is off";
    if (benchtest_running()) return "a bench test runs";
    const char *e = halt();
    if (!e) after_stop();
    return e;
}

// one instruction: a breakpoint (flag) where it goes, the one at PC out; caught within wait_ms, or later by
// debug_poll. F_TEMP: the instruction of a breakpoint alone (debug_go); it comes back at the first stop. F_RUN: a step
// of the user; breakpoints whose condition does not hold let it go on. over: a CALL or RST as one, and a jump back
// with a way out (DJNZ, JR cc, JP cc) as the whole loop
static const char *step_from_pc(bool over, uint32_t wait_ms, uint8_t flag) {
    static char err[96];
    uint8_t code[4], sw[2];
    const char *e = read_prog(pc, code, 4);
    if (!e) e = read_prog(prog_sp(), sw, 2);
    if (e) return e;
    z80next_regs_t r = {word(reg_at(0)), word(reg_at(1)), word(reg_at(3)), word(reg_at(4)), word(reg_at(5)), word(sw)};
    z80next_t n = z80next(code, pc, &r, over);
    uint16_t to = n.to, next = (uint16_t)(pc + n.len);
    if (flag == F_RUN) run_why = over ? (n.call ? "over" : "step") : "step";
    if (over && n.has_alt && (n.to == next || n.alt == next) && (n.to == next ? n.alt : n.to) < pc) {
        to = next;                              // a loop: on to the instruction after it
        run_why = "loop";
    } else if ((uint16_t)(to - pc) < (uint16_t)n.len) {     // into its own bytes (JR $, DJNZ $): the other way
        if (!n.has_alt) return "the instruction jumps to itself: a step would not end ('debug go', then 'debug stop')";
        to = n.alt;
    }
    if ((e = bp_add(to, flag)) != NULL) {
        snprintf(err, sizeof(err), "the next instruction at %04Xh: %s", to, e);
        return err;
    }
    int i = find_bp(pc);
    if (i >= 0 && bp[i].in) {
        take(i);
        lifted = true;
        lifted_at = pc;
    }
    stepping = true;
    if ((e = resume()) != NULL) return e;
    for (uint32_t t = 0; t < wait_ms; t++) {
        dpi_serve_ms(1);
        if (!marked()) continue;
        if ((e = halt()) != NULL) return e;
        int kind = after_stop();
        if (flag == F_TEMP || kind == STOP_REAL) return NULL;
        if ((e = debug_go()) != NULL) return e;  // a breakpoint whose condition did not hold: on to the step's end
        if (stopped) return NULL;
    }
    return NULL;
}

const char *debug_step(bool over) {
    if (!stopped) return "not stopped ('debug stop' first)";
    return step_from_pc(over, STEP_MS, F_RUN);
}

const char *debug_go(void) {
    if (!stopped) return "not stopped";
    // at a breakpoint: its instruction alone first, then the breakpoint back; a breakpoint there whose condition does
    // not hold: the same again (a loop over two breakpoints goes round here, without recursion)
    for (int round = 0; round < 1000; round++) {
        int i = find_bp(pc);
        if (i < 0 || !bp[i].in) return resume();
        uint16_t at = pc;
        const char *e = step_from_pc(false, STEP_MS, F_TEMP);
        if (e && stopped) {                     // no step there (into ROM): out, go, in again a moment later
            take(i);
            if ((e = resume()) != NULL) return e;
            dpi_serve_ms(2);
            if ((i = find_bp(at)) >= 0) put(i);
            return NULL;
        }
        if (e) return e;
        if (!stopped) {                         // not there in time (HALT): stop, the breakpoint back
            if ((e = halt()) != NULL) return e;
            after_stop();
        }
        if (last_stop == STOP_REAL) return NULL;     // the instruction led to a breakpoint that stops
        if (last_stop == STOP_INTERNAL) return resume();
    }
    return "breakpoints whose conditions do not hold, 1000 times in a row: stopped here";
}

// on to addr: a F_RUN breakpoint there (a breakpoint on the way stops first)
const char *debug_to(uint16_t addr) {
    if (orphan) return ORPHAN;
    if (!dpi_bus_sapi_running()) return "SAPI is off";
    const char *e = bp_add(addr, F_RUN);
    if (e) return e;
    run_why = "run to";
    stepping = true;
    return stopped ? debug_go() : NULL;
}

const char *debug_break_if(uint16_t addr, const char *cond, uint32_t every) {
    if (orphan) return ORPHAN;
    if (!dpi_bus_sapi_running()) return "SAPI is off";
    if (benchtest_running()) return "a bench test runs";
    cond_t c = {0};
    if (cond && *cond) {
        const char *e = parse_cond(cond, &c);
        if (e) return e;
    }
    int i = find_bp(addr);
    if (i < 0 || !(bp[i].flags & F_USER)) {
        const char *e = bp_add(addr, F_USER);
        if (e) return e;
        i = find_bp(addr);
    }
    bp[i].cond = c;
    bp[i].every = every;
    bp[i].hits = 0;
    return NULL;
}

const char *debug_break(uint16_t addr) {
    return debug_break_if(addr, NULL, 0);
}

const char *debug_clear(int32_t addr) {
    if (orphan) return ORPHAN;
    bool any = false;
    for (int i = nbp - 1; i >= 0; i--) {
        if ((addr < 0 || bp[i].addr == addr) && (bp[i].flags & F_USER)) {
            bp_drop(i, F_USER);
            any = true;
        }
    }
    for (int i = nbp - 1; i >= 0 && addr < 0; i--) {        // all: a pending 'to' or step too
        if (bp[i].flags & F_RUN) bp_drop(i, F_RUN);
    }
    if (addr < 0) stepping = false;
    arm(nbp > 0);
    return any || addr < 0 ? NULL : "no breakpoint there";
}

void debug_release(void) {
    if (stopped) debug_go();
    if (orphan) put_back();
    debug_clear(-1);
}

// SAPI reset or switched off: the program is gone. What is still ours in its memory goes back once SAPI runs again
// for a while (at the reset itself the writes did not get through, 2026-10-20), only where our bytes still are.
static void put_back(void) {
    for (int i = 0; i < nbp; i++) take(i);
    arm(false);
    uint8_t b[sizeof(dbgstub)];
    if (stub_left && !sapimem_read(DBG_AT, b, sizeof(b)) && !memcmp(b, dbgstub, sizeof(b))) {
        sapimem_write(DBG_AT, saved, BORROW);
    }
    nbp = 0;
    armed = orphan = stub_left = false;
}

void debug_poll(void) {
    static uint32_t resets;
    static bool was_on;
    static absolute_time_t next;
    uint32_t r = sniffer_counts().resets;
    bool on = dpi_bus_sapi_running(), reset = r != resets;
    resets = r;
    if ((stopped || nbp || armed) && !orphan && (reset || (was_on && !on))) {
        orphan = true;
        stub_left = stopped;
        stopped = lifted = stepping = false;
        why = "";
        printf("\n[debug] SAPI %s: the debugger lets go (no breakpoints)\n", on ? "reset" : "off");
    }
    was_on = on;
    if (orphan) {
        if (!on || reset) orphan_at = make_timeout_time_ms(300);
        else if (time_reached(orphan_at)) put_back();
        return;
    }
    if (!armed || stopped || !on || !time_reached(next)) return;
    next = make_timeout_time_ms(10);
    if (!marked()) return;
    if (halt()) {
        next = make_timeout_time_ms(1000);
        return;
    }
    if (after_stop() != STOP_REAL) {            // a breakpoint whose condition did not hold: on at once
        const char *e = debug_go();
        if (e) printf("\n[debug] %s\n", e);
        if (!stopped) return;
    }
    printf("\n[debug] stopped at %04Xh (%s)\n", pc, why);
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
        const char *e = write_prog(ssp(), w, 2);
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
    uint8_t *p = reg_at(i);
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

// "if A=03, every 5th, 2 passes" (empty: none)
static void cond_text(const bp_t *b, char *out, size_t size) {
    int k = 0;
    out[0] = 0;
    if (b->cond.what != C_NONE) k += snprintf(out, size, "if %s", b->cond.text);
    if (b->every > 1) k += snprintf(out + k, size - (size_t)k, "%severy %lu", k ? ", " : "", (unsigned long)b->every);
    if (k) snprintf(out + k, size - (size_t)k, ", %lu hit%s", (unsigned long)b->hits, b->hits == 1 ? "" : "s");
}

static void print_bps(void) {
    if (orphan) return;
    char s[NBP * 5 + 1] = "", c[64];
    int k = 0;
    for (int i = 0; i < nbp; i++) {
        if (bp[i].flags & F_USER) k += snprintf(s + k, sizeof(s) - (size_t)k, "%s%04X", k ? " " : "", bp[i].addr);
    }
    if (k) sh_line("breakpoints", "%s", s);
    for (int i = 0; i < nbp; i++) {
        cond_text(&bp[i], c, sizeof(c));
        if ((bp[i].flags & F_USER) && c[0]) sh_line("", "%04X %s", bp[i].addr, c);
    }
    for (int i = 0; i < nbp; i++) {
        if ((bp[i].flags & F_RUN) && !stopped) sh_line("on to", "%04X (%s)", bp[i].addr, run_why);
    }
}

void debug_print(void) {
    if (orphan) {
        sh_line("debug", "%s", ORPHAN);
        return;
    }
    if (!stopped) {
        sh_line("debug", "the program runs%s ('debug stop' stops it by NMI)",
                stepping ? ", a step not ended yet" : nbp ? " with breakpoints" : "");
        print_bps();
        return;
    }
    uint8_t ia_f = reg_at(NREG - 1)[0], i = reg_at(NREG - 1)[1];
    char f[9], f2[9];
    flags(f, reg_at(0)[0]);
    flags(f2, reg_at(6)[0]);
    sh_line("stopped", "at PC %04Xh (%s), SP %04Xh; interrupts %s", pc, why, prog_sp(),
            ia_f & 0x04 ? "on (IFF2)" : "off");
    sh_line("main", "AF %04X  BC %04X  DE %04X  HL %04X   flags %s", word(reg_at(0)), word(reg_at(1)),
            word(reg_at(2)), word(reg_at(3)), f);
    sh_line("index", "IX %04X  IY %04X  I %02X  R %02X", word(reg_at(4)), word(reg_at(5)), i, block[DBG_RREG - VARS]);
    sh_line("alternate", "AF' %04X  BC' %04X  DE' %04X  HL' %04X   flags %s", word(reg_at(6)), word(reg_at(7)),
            word(reg_at(8)), word(reg_at(9)), f2);
    uint8_t code[8], stk[16];
    if (!read_prog(pc, code, sizeof(code))) {
        sh_line("at PC", "%02X %02X %02X %02X %02X %02X %02X %02X", code[0], code[1], code[2], code[3], code[4],
                code[5], code[6], code[7]);
    }
    uint16_t s = prog_sp();                     // above the return address the NMI pushed
    if (!read_prog(s, stk, sizeof(stk))) {
        sh_line("stack", "%04X %04X %04X %04X %04X %04X %04X %04X (from %04Xh)", word(stk), word(stk + 2),
                word(stk + 4), word(stk + 6), word(stk + 8), word(stk + 10), word(stk + 12), word(stk + 14), s);
    }
    print_bps();
    if (warn) sh_line("note", "%s", warn);
}

size_t debug_json(char *buf, size_t size) {
    int n = snprintf(buf, size, "{\"stopped\":%s,\"stepping\":%s,\"why\":\"%s\",\"bps\":[", stopped ? "true" : "false",
                     stepping ? "true" : "false", stopped ? why : "");
    for (int i = 0, k = 0; i < nbp && !orphan; i++) {
        if (bp[i].flags & F_USER) n += snprintf(buf + n, size - (size_t)n, "%s\"%04X\"", k++ ? "," : "", bp[i].addr);
    }
    n += snprintf(buf + n, size - (size_t)n, "],\"conds\":{");      // conditions and passes, by address
    for (int i = 0, k = 0; i < nbp && !orphan; i++) {
        char c[64];
        cond_text(&bp[i], c, sizeof(c));
        if ((bp[i].flags & F_USER) && c[0]) {
            n += snprintf(buf + n, size - (size_t)n, "%s\"%04X\":\"%s\"", k++ ? "," : "", bp[i].addr, c);
        }
    }
    n += snprintf(buf + n, size - (size_t)n, "}");
    if (stopped) {
        n += snprintf(buf + n, size - (size_t)n, ",\"pc\":\"%04X\",\"sp\":\"%04X\",\"iff2\":%d,\"r\":\"%02X\","
                      "\"i\":\"%02X\",\"regs\":{", pc, prog_sp(), reg_at(NREG - 1)[0] & 0x04 ? 1 : 0,
                      block[DBG_RREG - VARS], reg_at(NREG - 1)[1]);
        for (int i = 0; i < NREG - 1; i++) {
            n += snprintf(buf + n, size - (size_t)n, "%s\"%s\":\"%04X\"", i ? "," : "", names[i], word(reg_at(i)));
        }
        n += snprintf(buf + n, size - (size_t)n, "},\"warn\":\"%s\"", warn ? warn : "");
    }
    n += snprintf(buf + n, size - (size_t)n, "}");
    return (size_t)n;
}

#else   // DPI-1L: no memory cycles

bool debug_stopped(void) { return false; }
bool debug_active(void) { return false; }
const char *debug_stop(void) { return "only on the DPI-1"; }
const char *debug_go(void) { return "only on the DPI-1"; }
const char *debug_step(bool over) { (void)over; return "only on the DPI-1"; }
const char *debug_break(uint16_t addr) { (void)addr; return "only on the DPI-1"; }
const char *debug_break_if(uint16_t addr, const char *cond, uint32_t every) { (void)addr, (void)cond, (void)every; return "only on the DPI-1"; }
const char *debug_to(uint16_t addr) { (void)addr; return "only on the DPI-1"; }
const char *debug_clear(int32_t addr) { (void)addr; return "only on the DPI-1"; }
void debug_release(void) {}
void debug_poll(void) {}
const char *debug_set(const char *reg, uint32_t value) { (void)reg, (void)value; return "only on the DPI-1"; }
void debug_print(void) {}
size_t debug_json(char *buf, size_t size) { return (size_t)snprintf(buf, size, "{\"stopped\":false,\"bps\":[],\"error\":\"only on the DPI-1\"}"); }
void debug_overlay(uint16_t addr, uint8_t *d, uint32_t n) { (void)addr, (void)d, (void)n; }
void debug_write_through(uint16_t addr, const uint8_t *d, uint32_t n) { (void)addr, (void)d, (void)n; }
bool debug_borrowed(uint16_t addr, uint32_t n) { (void)addr, (void)n; return false; }

#endif
