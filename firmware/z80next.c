// Where a Z80 instruction goes, see z80next.h. The decoding as in z80dis() of the web page (x y z p q of the
// opcode byte); tests/host/z80next_test.c checks the lengths against it.

#include "z80next.h"

// the length of an opcode without a prefix (CB, DD, ED, FD are handled before)
static int len_main(uint8_t op) {
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7, p = y >> 1, q = y & 1;
    if (x == 0) {
        switch (z) {
        case 0: return y < 2 ? 1 : 2;                       // NOP, EX AF,AF' / DJNZ, JR
        case 1: return q ? 1 : 3;                           // ADD HL,rp / LD rp,nn
        case 2: return p < 2 ? 1 : 3;                       // LD (BC),A ... / LD (nn),HL, LD (nn),A ...
        case 6: return 2;                                   // LD r,n
        default: return 1;
        }
    }
    if (x == 3) {
        switch (z) {
        case 2: case 4: return 3;                           // JP cc,nn / CALL cc,nn
        case 3: return y == 0 ? 3 : (y == 2 || y == 3) ? 2 : 1;     // JP nn / OUT (n),A, IN A,(n)
        case 5: return q && p == 0 ? 3 : 1;                 // CALL nn / PUSH
        case 6: return 2;                                   // ALU n
        default: return 1;
        }
    }
    return 1;
}

// with DD or FD: (HL) becomes (IX+d), one byte more
static bool idx_mem(uint8_t op) {
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
    if (x == 1) return (y == 6) != (z == 6);                // LD r,(IX+d), LD (IX+d),r (not HALT)
    if (x == 2) return z == 6;                              // ALU (IX+d)
    if (x == 0) return y == 6 && z >= 4 && z <= 6;          // INC, DEC, LD (IX+d),n
    return false;
}

static bool cond(int y, uint8_t f) {
    switch (y) {
    case 0: return !(f & 0x40);                             // NZ
    case 1: return f & 0x40;                                // Z
    case 2: return !(f & 0x01);                             // NC
    case 3: return f & 0x01;                                // C
    case 4: return !(f & 0x04);                             // PO
    case 5: return f & 0x04;                                // PE
    case 6: return !(f & 0x80);                             // P
    default: return f & 0x80;                               // M
    }
}

int z80next_len(const uint8_t code[4]) {
    uint8_t op = code[0];
    if (op == 0xDD || op == 0xFD) {
        op = code[1];
        if (op == 0xDD || op == 0xFD || op == 0xED) return 1;   // a lone prefix: the CPU goes on with the next byte
        if (op == 0xCB) return 4;                               // DD CB d op
        return 1 + len_main(op) + (idx_mem(op) ? 1 : 0);
    }
    if (op == 0xCB) return 2;
    if (op == 0xED) return (code[1] & 0xC7) == 0x43 ? 4 : 2;    // LD (nn),rp / LD rp,(nn)
    return len_main(op);
}

z80next_t z80next(const uint8_t code[4], uint16_t pc, const z80next_regs_t *r, bool over) {
    z80next_t n = {z80next_len(code), 0, 0, false, false};
    uint16_t next = (uint16_t)(pc + n.len);
    n.to = next;
    uint8_t op = code[0], f = (uint8_t)r->af;
    uint16_t idx = r->hl;
    int i = 1;                                              // the operands from here
    if (op == 0xDD || op == 0xFD) {
        if (n.len == 1) return n;
        idx = op == 0xDD ? r->ix : r->iy;
        op = code[1];
        i = 2;
    }
    if (op == 0xCB) return n;
    if (op == 0xED) {
        if (i == 1 && (code[1] & 0xC7) == 0x45) n.to = r->sp_word;     // RETN, RETI
        return n;
    }
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
    uint16_t nn = (uint16_t)(code[i] | code[i + 1] << 8);
    uint16_t rel = (uint16_t)(next + (int8_t)code[i]);
    // a conditional branch: 'to' the way the flags say, 'alt' the other way
#define BRANCH(taken, target)                                                                                         \
    do {                                                                                                              \
        n.has_alt = true;                                                                                             \
        n.to = (taken) ? (target) : next;                                                                             \
        n.alt = (taken) ? next : (target);                                                                            \
    } while (0)
    if (x == 0 && z == 0 && y >= 2) {
        if (y == 2) BRANCH(((r->bc >> 8) - 1) & 0xFF, rel);    // DJNZ
        else if (y == 3) n.to = rel;                            // JR
        else BRANCH(cond(y - 4, f), rel);                       // JR cc
    } else if (x == 3) {
        switch (z) {
        case 0: BRANCH(cond(y, f), r->sp_word); break;          // RET cc
        case 1:
            if (y == 1) n.to = r->sp_word;                      // RET
            else if (y == 5) n.to = idx;                        // JP (HL), JP (IX), JP (IY)
            break;
        case 2: BRANCH(cond(y, f), nn); break;                  // JP cc,nn
        case 3: if (y == 0) n.to = nn; break;                   // JP nn
        case 4:                                                 // CALL cc,nn
            if (cond(y, f)) {
                n.call = true;
                if (!over) n.to = nn;
            }
            break;
        case 5:
            if (y == 1) {                                       // CALL nn
                n.call = true;
                if (!over) n.to = nn;
            }
            break;
        case 7:                                                 // RST
            n.call = true;
            if (!over) n.to = (uint16_t)(y * 8);
            break;
        }
    }
#undef BRANCH
    return n;
}
