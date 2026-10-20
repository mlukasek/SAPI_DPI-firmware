// Where a Z80 instruction goes (the light debugger, stage 2, 2026-10-20; debug.c): its length and the address of
// the next instruction, with the conditions taken from the flags (and B for DJNZ). No memory and no bus here: the
// caller gives the bytes at PC, the registers and the word at SP (the return address of RET).

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t af, bc, hl, ix, iy;
    uint16_t sp_word;                   // the word at (SP): where RET, RETI and RETN go
} z80next_regs_t;

typedef struct {
    int len;                            // 1-4 bytes
    uint16_t to;                        // the next instruction
    uint16_t alt;                       // a conditional branch: the other way (has_alt)
    bool has_alt;
    bool call;                          // CALL or RST taken (over: 'to' is the instruction after it)
} z80next_t;

// code: 4 bytes at pc; over: a CALL or RST counts as one instruction (to = pc + len)
z80next_t z80next(const uint8_t code[4], uint16_t pc, const z80next_regs_t *r, bool over);

// the length alone (the same decoding)
int z80next_len(const uint8_t code[4]);
