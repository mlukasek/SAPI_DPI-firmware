/* Emulated RAM disk test (step 20), ZRD-1V / ZRMD-1 on 68h. Pages are read as Bad Apple reads them:
 * A8 (69h+1), A16 (6Bh), A0 = 0, then INIR of 256 bytes from the data port.
 *   ZRDT S [n] 16-bit sum of every 64 KB of the first n x 64 KB (64 = all 4 MB; compare with the PC)
 *   ZRDT T     read 1 MB (4096 pages), INIR only: speed
 *   ZRDT R     2048 pages in a pseudo-random order: misses
 *   ZRDT W     write a pattern into 64 pages at 3F0000h, read it back, compare; then restore the old content
 */
#include <stdio.h>
#include <stdlib.h>

unsigned int g_page;                    /* A8-A21 */
unsigned int g_sum;
unsigned char g_buf[256];
unsigned char g_save[64][256];

void rdpage(void)
{
#asm
    ld hl,(_g_page)
    ld a,l
    out (06Ah),a                ; A8-A15
    ld a,h
    out (06Bh),a                ; A16-A21
    xor a
    out (069h),a                ; A0-A7
    ld hl,_g_buf
    ld bc,0068h                 ; B = 0: 256 bytes, C = data port
    inir
#endasm
}

void wrpage(void)
{
#asm
    ld hl,(_g_page)
    ld a,l
    out (06Ah),a
    ld a,h
    out (06Bh),a
    xor a
    out (069h),a
    ld hl,_g_buf
    ld bc,0068h
    otir
#endasm
}

void sumpage(void)
{
#asm
    ld hl,_g_buf
    ld de,(_g_sum)
    ld b,0
.sp1
    ld a,(hl)
    add a,e
    ld e,a
    jr nc,sp2
    inc d
.sp2
    inc hl
    djnz sp1
    ld (_g_sum),de
#endasm
}

int main(int argc, char **argv)
{
    unsigned char mode = argc > 1 ? argv[1][0] : 'S';
    unsigned int i, j, bad = 0, x = 12345;
    if (mode == 'S') {
        unsigned int nblocks = argc > 2 ? atoi(argv[2]) : 64;
        for (i = 0; i < nblocks; i++) {
            g_sum = 0;
            for (j = 0; j < 256; j++) {
                g_page = i * 256 + j;
                rdpage();
                sumpage();
            }
            printf("%04X ", g_sum);
        }
        printf("\n");
    } else if (mode == 'T') {
        for (g_page = 0; g_page < 4096; g_page++) rdpage();
        printf("1 MB read\n");
    } else if (mode == 'I') {           /* two streams, as Bad Apple (video and music): pages from 040000h and 200000h */
        for (i = 0; i < 2048; i++) {
            g_page = 0x0400 + i;
            rdpage();
            g_page = 0x2000 + i;
            rdpage();
        }
        printf("2 x 2048 interleaved pages read\n");
    } else if (mode == 'R') {
        for (i = 0; i < 2048; i++) {
            x = x * 25173 + 13849;
            g_page = x & 0x3FFF;
            rdpage();
        }
        printf("2048 random pages read\n");
    } else if (mode == 'W') {
        for (i = 0; i < 64; i++) {      /* keep the old content */
            g_page = 0x3F00 + i;
            rdpage();
            for (j = 0; j < 256; j++) g_save[i][j] = g_buf[j];
        }
        for (i = 0; i < 64; i++) {
            for (j = 0; j < 256; j++) g_buf[j] = (unsigned char)(i * 7 + j);
            g_page = 0x3F00 + i;
            wrpage();
        }
        for (i = 0; i < 64; i++) {
            g_page = 0x3F00 + i;
            rdpage();
            for (j = 0; j < 256; j++) if (g_buf[j] != (unsigned char)(i * 7 + j)) bad++;
        }
        for (i = 0; i < 64; i++) {      /* the old content back */
            for (j = 0; j < 256; j++) g_buf[j] = g_save[i][j];
            g_page = 0x3F00 + i;
            wrpage();
        }
        printf("64 pages written and read back: %u bad bytes; old content restored\n", bad);
    }
    return 0;
}
