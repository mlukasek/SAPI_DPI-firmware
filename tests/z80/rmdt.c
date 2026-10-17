/* Emulated RAM disk RMD-1 test (2026-10-17), on 40h-45h as the BIOSes of J. Biba, R. Perina and ELIS use it:
 * OUT 40h row (A16-A19), OUT 41h / 45h A8-A15 with A0-A7 = 00h / 80h, then OUT 43h and 128x IN 42h to read a
 * record, or 128x OUT 42h to write one.
 *   RMDT S     16-bit sum of every 64 KB row (16 rows = 1 MB; compare with the PC)
 *   RMDT W     write a pattern into all of it, read it back, compare (the content is lost: an E5h fill follows)
 *   RMDT A     the address counter: A7 carries into A8, A15 does not carry into the row
 *   RMDT E     fill all of it with E5h (an empty CP/M disk)
 */
#include <stdio.h>
#include <stdlib.h>

#define P 0x40                          /* base port, as in the asm below */

unsigned char g_row, g_hi, g_half;      /* where: row, A8-A15, A7 */
unsigned char g_buf[256];
unsigned int g_sum;

void setaddr(void)
{
#asm
    ld a,(_g_row)
    out (040h),a
    ld a,(_g_hi)
    ld c,a
    ld a,(_g_half)
    or a
    ld a,c
    jr nz,sa1
    out (041h),a                ; A0-A7 = 00h
    ret
.sa1
    out (045h),a                ; A0-A7 = 80h
#endasm
}

void rdrec(void)                        /* 128 bytes into g_buf */
{
    setaddr();
#asm
    out (043h),a                ; prepare read: the latch takes the first byte
    ld hl,_g_buf
    ld bc,08042h
    inir
#endasm
}

void rd256(void)                        /* 256 bytes from one address setting into g_buf */
{
    setaddr();
#asm
    out (043h),a
    ld hl,_g_buf
    ld bc,00042h
    inir
#endasm
}

void wrrec(void)                        /* 128 bytes from g_buf */
{
    setaddr();
#asm
    ld hl,_g_buf
    ld bc,08042h
    otir
#endasm
}

void sumrec(void)
{
    unsigned char k;
    for (k = 0; k < 128; k++) g_sum += g_buf[k];
}

unsigned char pat(unsigned char i)
{
    return (unsigned char)(i * 3 + g_hi * 7 + g_row * 13 + (g_half ? 0x55 : 0));
}

int main(int argc, char **argv)
{
    unsigned char mode = argc > 1 ? argv[1][0] : 'S';
    unsigned int i, bad = 0, h;
    unsigned char a, b;
    if (mode == 'S') {
        for (g_row = 0; g_row < 16; g_row++) {
            g_sum = 0;
            for (h = 0; h < 512; h++) {
                g_hi = (unsigned char)(h >> 1);
                g_half = (unsigned char)(h & 1);
                rdrec();
                sumrec();
            }
            printf("%04X ", g_sum);
        }
        printf("\n");
    } else if (mode == 'W' || mode == 'E') {
        for (g_row = 0; g_row < 16; g_row++) {
            for (h = 0; h < 512; h++) {
                g_hi = (unsigned char)(h >> 1);
                g_half = (unsigned char)(h & 1);
                for (i = 0; i < 128; i++) g_buf[i] = mode == 'E' ? 0xE5 : pat((unsigned char)i);
                wrrec();
            }
            printf("%c", mode == 'E' ? '.' : 'w');
        }
        if (mode == 'W') {
            for (g_row = 0; g_row < 16; g_row++) {
                for (h = 0; h < 512; h++) {
                    g_hi = (unsigned char)(h >> 1);
                    g_half = (unsigned char)(h & 1);
                    rdrec();
                    for (i = 0; i < 128; i++) {
                        if (g_buf[i] != pat((unsigned char)i)) {
                            if (bad < 5) printf("\nrow %X %02X%02X: %02X, not %02X", g_row, g_hi, g_half ? 0x80 + i : i,
                                                g_buf[i], pat((unsigned char)i));
                            bad++;
                        }
                    }
                }
                printf("r");
            }
        }
        printf("\n%s: %u bad bytes\n", mode == 'E' ? "fill E5h" : "write and read 1 MB", bad);
    } else if (mode == 'F') {           /* the first records in each row that are not all E5h */
        for (g_row = 0; g_row < 16; g_row++) {
            for (h = 0, bad = 0; h < 512 && bad < 2; h++) {
                g_hi = (unsigned char)(h >> 1);
                g_half = (unsigned char)(h & 1);
                rdrec();
                for (i = 0; i < 128; i++) {
                    if (g_buf[i] != 0xE5) {
                        printf("row %X rec %03X byte %02X: %02X %02X %02X %02X\n", g_row, h, i, g_buf[i], g_buf[i + 1],
                               g_buf[i + 2], g_buf[i + 3]);
                        bad++;
                        break;
                    }
                }
            }
        }
    } else if (mode == 'A') {
        /* records with their own number, then one setting read across them */
        g_row = 1; g_hi = 0x12; g_half = 1;
        for (i = 0; i < 128; i++) g_buf[i] = 0xA0;
        wrrec();
        g_hi = 0x13; g_half = 0;
        for (i = 0; i < 128; i++) g_buf[i] = 0xB0;
        wrrec();
        g_hi = 0x12; g_half = 1;
        rd256();
        a = g_buf[127];                 /* plain ifs: sccz80 got a ?: with && inside printf wrong */
        b = g_buf[128];
        printf("A7 -> A8: ");
        if (a != 0xA0) printf("WRONG");
        else if (b != 0xB0) printf("WRONG");
        else printf("carries, OK");
        printf(" (%02X %02X)\n", a, b);
        /* the last record of row 1 and the first of row 1 again: A15 must not carry into the row */
        g_row = 1; g_hi = 0xFF; g_half = 1;
        for (i = 0; i < 128; i++) g_buf[i] = 0xC1;
        wrrec();
        g_hi = 0x00; g_half = 0;
        for (i = 0; i < 128; i++) g_buf[i] = 0xD1;
        wrrec();
        g_row = 2;
        for (i = 0; i < 128; i++) g_buf[i] = 0xE2;
        wrrec();
        g_row = 1; g_hi = 0xFF; g_half = 1;
        rd256();
        a = g_buf[127];
        b = g_buf[128];
        printf("A15 -> row: ");
        if (b == 0xE2) printf("carries, WRONG");
        else if (a != 0xC1) printf("WRONG");
        else if (b != 0xD1) printf("WRONG");
        else printf("no carry, OK");
        printf(" (%02X %02X)\n", a, b);
    }
    return 0;
}
