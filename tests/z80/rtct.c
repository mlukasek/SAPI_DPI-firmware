/* RTC 72421 test (step 21), ZRMD-1 clock on 70h-7Fh.
 *   RTCT       read the time (HOLD, 13 registers, HOLD = 0 as RTC421.COM)
 *   RTCT T     test: the 1 s IRQ flag, HOLD, setting the time over the new year as RTC421.COM, 12 h mode,
 *              STOP, 30 s adjust. The card keeps the test time: 'time rtc' on the DPI console sets it back.
 */
#include <stdio.h>

unsigned char g_r, g_v;
unsigned char t[13];

void rd(void)
{
#asm
    ld a,(_g_r)
    or 070h
    ld c,a
    in a,(c)
    and 0Fh
    ld (_g_v),a
#endasm
}

void wr(void)
{
#asm
    ld a,(_g_r)
    or 070h
    ld c,a
    ld a,(_g_v)
    out (c),a
#endasm
}

unsigned char R(unsigned char r)
{
    g_r = r;
    rd();
    return g_v;
}

void W(unsigned char r, unsigned char v)
{
    g_r = r;
    g_v = v;
    wr();
}

void readall(void)
{
    unsigned char i;
    W(13, 1);                           /* HOLD */
    for (i = 0; i < 13; i++) t[i] = R(i);
    W(13, 0);
}

void show(char *what)
{
    printf("%-10s %d%d-%d%d-%d%d W%d %d%d:%d%d:%d%d\n", what, t[11], t[10], t[9], t[8], t[7], t[6], t[12],
           t[5], t[4], t[3], t[2], t[1], t[0]);
}

/* n rising edges of the IRQ flag (period 1 s); hold = 1 keeps HOLD on while clearing the flag */
unsigned int wait_flags(unsigned char n, unsigned char hold)
{
    unsigned int polls = 0;
    while (n--) {
        W(13, hold);                    /* IRQ FLAG <- 0 */
        while (!(R(13) & 4)) polls++;
    }
    return polls;
}

unsigned char sec(void)
{
    return R(0) + 10 * R(1);
}

int main(int argc, char **argv)
{
    unsigned char i, s0, s1, s2;
    unsigned int p;
    static unsigned char set[13] = {8, 5, 9, 5, 3, 2, 1, 3, 2, 1, 6, 2, 4};    /* 26-12-31 23:59:58 Thursday */
    printf("CD %X CE %X CF %X\n", R(13), R(14), R(15));
    readall();
    show("now");
    if (argc < 2 || argv[1][0] != 'T') return 0;

    W(14, 4);                           /* period 1 s, MASK 0 */
    for (i = 0; i < 3; i++) {
        p = wait_flags(1, 0);
        readall();
        show("flag");
        printf("           %u polls\n", p);
    }

    W(13, 1);
    s0 = sec();
    wait_flags(2, 1);
    s1 = sec();
    W(13, 0);
    s2 = sec();
    printf("HOLD: %u, 2 flags later %u, released %u\n", s0, s1, s2);

    W(15, 1);                           /* as RTC421.COM: RESET, 24 h, RESET off, STOP, HOLD, digits, HOLD off, run */
    W(15, 5);
    W(15, 4);
    W(15, 6);
    W(13, 1);
    for (i = 0; i < 13; i++) W(i, set[i]);
    W(13, 0);
    W(15, 4);
    readall();
    show("set");
    wait_flags(3, 0);
    readall();
    show("+3 flags");

    W(15, 0);                           /* 12 h */
    readall();
    show("12 h");
    W(15, 4);

    W(15, 6);                           /* STOP for 2 flags */
    wait_flags(2, 0);
    readall();
    show("stopped");
    W(15, 4);
    wait_flags(1, 0);
    readall();
    show("run +1");

    W(0, 0);                            /* seconds 40, then 30 s adjust: the next minute */
    W(1, 4);
    readall();
    show("sec 40");
    W(13, 8);
    readall();
    show("30s adj");
    printf("CD %X CE %X CF %X\n", R(13), R(14), R(15));
    return 0;
}
