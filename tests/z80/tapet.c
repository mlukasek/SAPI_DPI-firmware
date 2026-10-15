/* DSM-1 cassette test on 18h (or -DB=0x10).
 *   TAPET W   record 3 blocks (10 10 10, type, 64 bytes of a pattern), a gap after each, motor off
 *   TAPET R   play: only read and remember (as a real reader would keep up); then split the blocks by the gaps,
 *             check MIKOS blocks (275 B, 10 10 10, sum of bytes 3..271 = byte 272), count overruns
 */
#include <stdio.h>
#include <stdlib.h>

#ifndef B
#define B 0x18                          /* zcc ... -DB=0x10 for the card on 10h */
#endif
#define MAXB 80

static unsigned int blen[MAXB];
static unsigned char tape[9000];

static void tx(unsigned char c)
{
    while (!(inp(B + 1) & 0x40)) ;
    outp(B + 2, c);
}

static void wait_loops(unsigned int n)
{
    while (n--) inp(B + 1);
}

int main(int argc, char **argv)
{
    unsigned int nb = 0, n = 0, i, k, idle = 0, overruns = 0, off, quiet = 0;
    unsigned long total = 0;
    unsigned char c, mode = argc > 1 ? argv[1][0] : 'R';
    outp(B + 3, 0);
    outp(B + 1, 0x1F);                  /* 8N2, as MIKOS */
    if (mode == 'W') {
        outp(B, 0x30);                  /* relay + KAZ, RD = 0: record */
        wait_loops(4000);
        for (k = 1; k <= 3; k++) {
            tx(0x10); tx(0x10); tx(0x10);
            tx((unsigned char)k);
            for (i = 0; i < 64; i++) tx((unsigned char)(k * 64 + i));
            wait_loops(8000);           /* a gap */
        }
        while (!(inp(B + 1) & 0x40)) ;
        wait_loops(400);                /* the last character leaves */
        outp(B, 0x10);                  /* motor off */
        outp(B, 0x00);
        printf("recorded 3 blocks of 68 bytes\n");
        return 0;
    }
    outp(B, 0x38);                      /* relay + KAZ + RD: play */
    for (;;) {
        c = inp(B + 1);
        if (c & 0x80) {
            if (inp(B) & 0x02) overruns++;
            c = inp(B + 2);
            if (idle > 300 && n && nb < MAXB) {     /* a gap: the block before is complete */
                blen[nb++] = n;
                n = 0;
            }
            if (total < sizeof(tape)) tape[total] = c;
            n++;
            total++;
            idle = 0;
            quiet = 0;
        } else if (++idle > 60000) {
            idle = 1000;                /* still a gap */
            if (total && ++quiet >= 3) break;   /* about 20 s of nothing: the end (TOOL 80 has a 6 s gap) */
        }
    }
    if (n && nb < MAXB) blen[nb++] = n;
    outp(B, 0x10);
    outp(B, 0x00);
    k = 0;
    off = 0;
    for (i = 0; i < nb; i++) {
        unsigned char ok = 0, *p = tape + off;
        if (blen[i] == 275 && p[0] == 0x10 && off + 275 <= sizeof(tape)) {
            unsigned char s = 0;
            unsigned int j;
            for (j = 3; j < 272; j++) s += p[j];
            ok = s == p[272] ? 1 : 2;
        }
        printf("%u:%u%s ", i, blen[i], ok == 1 ? "ok" : (ok == 2 ? "BAD" : ""));
        if (ok == 1) k++;
        off += blen[i];
    }
    printf("\n%u blocks, %lu bytes, %u MIKOS checksums OK, %u overruns\n", nb, total, k, overruns);
    return 0;
}
