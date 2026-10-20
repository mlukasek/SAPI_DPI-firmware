// z80next (firmware/z80next.c) on the PC: the lengths against z80dis() of the web page, then the jumps.
//   node tests/host/z80next_lens.js > lens.txt
//   cl /nologo /I firmware tests\host\z80next_test.c firmware\z80next.c && z80next_test lens.txt
// (MSVC: a "x64 Native Tools" prompt or vcvars64.bat first)

#include <stdio.h>
#include <string.h>

#include "z80next.h"

static int bad;

static void expect(const char *what, unsigned got, unsigned want) {
    if (got != want) {
        printf("BAD %s: %04X, want %04X\n", what, got, want);
        bad++;
    }
}

int main(int argc, char **argv) {
    int n = 0;
    if (argc > 1) {
        FILE *f = fopen(argv[1], "r");
        if (!f) {
            printf("no %s\n", argv[1]);
            return 1;
        }
        char line[64];
        while (fgets(line, sizeof(line), f)) {
            unsigned b[4], len;
            if (sscanf(line, "%2x%2x%2x%2x %u", &b[0], &b[1], &b[2], &b[3], &len) != 5) continue;
            uint8_t code[4] = {(uint8_t)b[0], (uint8_t)b[1], (uint8_t)b[2], (uint8_t)b[3]};
            int l = z80next_len(code);
            if (l != (int)len) {
                printf("BAD length %02X %02X %02X %02X: %d, z80dis %u\n", b[0], b[1], b[2], b[3], l, len);
                bad++;
            }
            n++;
        }
        fclose(f);
    }
    // the jumps; F: S 80, Z 40, P/V 04, C 01
    z80next_regs_t r = {.af = 0x0040, .bc = 0x0200, .hl = 0x1234, .ix = 0x2345, .iy = 0x3456, .sp_word = 0x4567};
    struct {
        const char *name;
        uint8_t code[4];
        uint16_t af, bc;
        int over;
        unsigned to, alt;
    } t[] = {
        {"NOP", {0x00}, 0x0040, 0x0200, 0, 0x9001, 0},
        {"JP nn", {0xC3, 0x00, 0x01}, 0x0040, 0x0200, 0, 0x0100, 0},
        {"JP NZ (Z=1)", {0xC2, 0x00, 0x01}, 0x0040, 0x0200, 0, 0x9003, 0x0100},
        {"JP NZ (Z=0)", {0xC2, 0x00, 0x01}, 0x0000, 0x0200, 0, 0x0100, 0x9003},
        {"JP C (C=1)", {0xDA, 0x00, 0x01}, 0x0001, 0x0200, 0, 0x0100, 0x9003},
        {"JP PE (P=1)", {0xEA, 0x00, 0x01}, 0x0004, 0x0200, 0, 0x0100, 0x9003},
        {"JP M (S=0)", {0xFA, 0x00, 0x01}, 0x0000, 0x0200, 0, 0x9003, 0x0100},
        {"JR -2", {0x18, 0xFE}, 0x0040, 0x0200, 0, 0x9000, 0},
        {"JR Z,+5 (Z=1)", {0x28, 0x05}, 0x0040, 0x0200, 0, 0x9007, 0x9002},
        {"JR NC,+5 (C=0)", {0x30, 0x05}, 0x0040, 0x0200, 0, 0x9007, 0x9002},
        {"DJNZ (B=2)", {0x10, 0xFE}, 0x0040, 0x0200, 0, 0x9000, 0x9002},
        {"DJNZ (B=1)", {0x10, 0xFE}, 0x0040, 0x0100, 0, 0x9002, 0x9000},
        {"DJNZ (B=0)", {0x10, 0xFE}, 0x0040, 0x0000, 0, 0x9000, 0x9002},
        {"CALL nn", {0xCD, 0x05, 0x00}, 0x0040, 0x0200, 0, 0x0005, 0},
        {"CALL nn over", {0xCD, 0x05, 0x00}, 0x0040, 0x0200, 1, 0x9003, 0},
        {"CALL Z (Z=1)", {0xCC, 0x05, 0x00}, 0x0040, 0x0200, 0, 0x0005, 0},
        {"CALL NZ (Z=1)", {0xC4, 0x05, 0x00}, 0x0040, 0x0200, 0, 0x9003, 0},
        {"RST 38h", {0xFF}, 0x0040, 0x0200, 0, 0x0038, 0},
        {"RST 38h over", {0xFF}, 0x0040, 0x0200, 1, 0x9001, 0},
        {"RET", {0xC9}, 0x0040, 0x0200, 0, 0x4567, 0},
        {"RET Z (Z=1)", {0xC8}, 0x0040, 0x0200, 0, 0x4567, 0x9001},
        {"RET NZ (Z=1)", {0xC0}, 0x0040, 0x0200, 0, 0x9001, 0x4567},
        {"RETI", {0xED, 0x4D}, 0x0040, 0x0200, 0, 0x4567, 0},
        {"RETN", {0xED, 0x45}, 0x0040, 0x0200, 0, 0x4567, 0},
        {"JP (HL)", {0xE9}, 0x0040, 0x0200, 0, 0x1234, 0},
        {"JP (IX)", {0xDD, 0xE9}, 0x0040, 0x0200, 0, 0x2345, 0},
        {"JP (IY)", {0xFD, 0xE9}, 0x0040, 0x0200, 0, 0x3456, 0},
        {"LDIR", {0xED, 0xB0}, 0x0040, 0x0200, 0, 0x9002, 0},
        {"LD (IX+5),12h", {0xDD, 0x36, 0x05, 0x12}, 0x0040, 0x0200, 0, 0x9004, 0},
        {"LD (nn),SP", {0xED, 0x73, 0x36, 0x00}, 0x0040, 0x0200, 0, 0x9004, 0},
        {"HALT", {0x76}, 0x0040, 0x0200, 0, 0x9001, 0},
        {"DD DD", {0xDD, 0xDD, 0x21}, 0x0040, 0x0200, 0, 0x9001, 0},
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        r.af = t[i].af;
        r.bc = t[i].bc;
        z80next_t x = z80next(t[i].code, 0x9000, &r, t[i].over);
        char w[64];
        snprintf(w, sizeof(w), "%s to", t[i].name);
        expect(w, x.to, t[i].to);
        snprintf(w, sizeof(w), "%s alt", t[i].name);
        expect(w, x.has_alt ? x.alt : 0, t[i].alt);
    }
    printf("%d lengths, %d jumps: %d bad\n", n, (int)(sizeof(t) / sizeof(t[0])), bad);
    return bad ? 1 : 0;
}
