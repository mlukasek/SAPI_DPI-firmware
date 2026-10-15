/* DSM-1 test on 18h (step 19): modem status, a greeting, echo of what comes until ESC, then a count. */
#include <stdio.h>
#include <stdlib.h>

static unsigned char B = 0x18;

static void tx(unsigned char c)
{
    while (!(inp(B + 1) & 0x40)) ;      /* TBRE */
    outp(B + 2, c);
}

static void txs(const char *s)
{
    while (*s) tx((unsigned char)*s++);
}

int main(int argc, char **argv)
{
    unsigned char c, st;
    unsigned int n = 0;
    if (argc > 1) B = (unsigned char)strtol(argv[1], NULL, 16);
    outp(B + 3, 0);                     /* UART reset */
    outp(B + 1, 0x0D);                  /* 8N1 */
    outp(B + 0, 0x03);                  /* DTR, RTS */
    st = inp(B);
    printf("DSM-1 %02Xh: modem %02X (DCD %s), UART %02X\n", B, st, (st & 0x20) ? "inactive" : "active", inp(B + 1));
    txs("HELLO FROM SAPI, DSM-1 ON 18H\r\n");
    printf("echo until ESC...\n");
    for (;;) {
        if (inp(B + 1) & 0x80) {        /* DR */
            c = inp(B + 2);
            if (c == 0x1B) break;
            n++;
            tx(c);
        }
    }
    txs("\r\nBYE\r\n");
    printf("%u characters echoed\n", n);
    return 0;
}
