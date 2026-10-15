/* Which port answers the Repository API: INFO (95h) on B0h and C0h (step 15 test). */
#include <stdio.h>
#include <stdlib.h>

static void info(unsigned char port)
{
    unsigned char s, i;
    outp(port, 0x95);
    s = inp(port);
    printf("port %02X: status %02X", port, s);
    if (s == 0x02) {
        printf(" INFO");
        for (i = 0; i < 16; i++) printf(" %02X", inp(port + 1));
    }
    printf("\n");
}

int main(void)
{
    info(0xB0);
    info(0xC0);
    return 0;
}
