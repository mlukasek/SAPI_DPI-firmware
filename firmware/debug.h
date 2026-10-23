// The light debugger (2026-10-20, docs/plan.md point 7; DPI-1 only, docs/funkce/debug.md): the program of SAPI
// stopped by NMI into a handler in borrowed RAM (tests/z80/dbgstub.asm at 0066h-00D1h; what was there is kept and
// put back on 'go'), its registers shown and changed, then it goes on with RETN. Stage 2: breakpoints by RST 30h
// (the DPI keeps a few bytes at 0030h-0037h meanwhile) and steps (a temporary breakpoint where the instruction
// goes, z80next.c). No PIO: bus master and NMI only. Stage 3 (2026-10-23): a breakpoint with a condition (a register
// or a byte of memory against a value) and 'every n' (it stops only at every n-th pass with the condition true;
// otherwise the DPI lets the program go on at once and counts), 'over' on a jump back with a way out (DJNZ, JR cc,
// JP cc) runs the loop to its end, 'to' runs to an address.
// Console 'debug [stop|go|step|over|to <addr>|set <reg> <hex>|break <addr> [if <cond>] [every <n>]|clear <addr>|all]',
// web GET /api/v1/debug, MCP tool 'debug'.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool debug_stopped(void);
bool debug_active(void);                            // stopped, or breakpoints in the memory of SAPI
const char *debug_stop(void);                       // NULL or why not
const char *debug_go(void);
const char *debug_step(bool over);                  // one instruction; over: a CALL or RST, or a loop, as one
const char *debug_to(uint16_t addr);                // go on up to addr (or a breakpoint before it)
const char *debug_set(const char *reg, uint32_t value);
const char *debug_break(uint16_t addr);
// cond: "A=03", "HL>=2000", "B<>0", "SP<9000", "(HL)=FF", "(9000)!=00", "(IX)<80" (= == != <> < > <= >=, hex) or
// NULL; every: stop at every n-th pass with the condition true (0 or 1: each); an existing one takes the new ones
const char *debug_break_if(uint16_t addr, const char *cond, uint32_t every);
const char *debug_clear(int32_t addr);              // -1: all
void debug_release(void);                           // go on and no breakpoints (before a restart of the DPI)
void debug_poll(void);                              // main loop: a breakpoint reached, SAPI reset
void debug_print(void);                             // console
size_t debug_json(char *buf, size_t size);          // web

// The borrowed bytes (0066h-00D1h while stopped, 0030h-0037h and the breakpoints while set): reads of them show
// what the program had there, writes go there (memweb.c, so that the web and 'bus dump' see the memory of the
// program, not the debugger's)
void debug_overlay(uint16_t addr, uint8_t *d, uint32_t n);
void debug_write_through(uint16_t addr, const uint8_t *d, uint32_t n);
bool debug_borrowed(uint16_t addr, uint32_t n);     // the range touches the borrowed bytes
