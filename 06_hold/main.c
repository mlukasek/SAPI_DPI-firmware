// DPI firmware, step 6: bus master mode, part 1 - /HOLD and /HLDA (JP1/JP2 on DPI-1L in BM)
//
// What to try here:
//  - bm_hold.c: asking the Z80 for the bus (/HOLD = Z80 /BUSRQ) and getting it (/HLDA = /BUSAK),
//    the BM rules from navrh.md, a timeout so the Z80 is never stopped for good
//  - measuring short times with the Cortex-M33 cycle counter (DWT CYCCNT, 6.67 ns)
//  - save_and_disable_interrupts(): nothing may make the hold longer
// Nothing is driven on the bus in this step except /HOLD itself.
//
// Commands (type into the terminal, finish with Enter):
//   help                 list of commands
//   pins                 print all bus signals once
//   hold [us]            take the bus for us microseconds (default 10, max 500), print times and pins
//   holdtest [n] [us]    n holds (default 1000) of us microseconds, statistics, check SAPI keeps running
//   stats                reads and writes per port during one second
//   rtl                  reset SAPI over /RTL

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "dpi_bus.h"
#include "sniffer.h"
#include "bm_hold.h"

#define LINE_MAX 32
#define HOLDTEST_MAX 4096

static void print_help(void) {
    printf("\nDPI step 6: bus master, /HOLD and /HLDA (JP1/JP2 in BM)\n");
    printf("  help               this text\n");
    printf("  pins               print all bus signals once\n");
    printf("  hold [us]          take the bus for us microseconds (default 10, max 500)\n");
    printf("  holdtest [n] [us]  n holds (default 1000), statistics\n");
    printf("  stats              reads and writes per port during one second\n");
    printf("  rtl                reset SAPI over /RTL\n");
}

static inline unsigned pin_level(uint pin) {
    return (dpi_bus_read() >> pin) & 1u;
}

// reads and writes per port during one second; returns the total number of I/O cycles
static uint32_t stats(bool print) {
    static uint32_t r[256], w[256];
    memset(r, 0, sizeof(r));
    memset(w, 0, sizeof(w));
    sniffer_flush();
    io_cycle_t c;
    uint32_t total = 0;
    absolute_time_t end = make_timeout_time_ms(1000);
    while (!time_reached(end)) {
        if (sniffer_poll(&c, true, true)) {
            if (c.kind == 'R') r[c.addr]++; else w[c.addr]++;
            total++;
        }
    }
    if (print) {
        printf("port   reads/s  writes/s\n");
        for (int port = 0; port < 256; port++) {
            if (r[port] || w[port]) {
                printf("  %02X  %8lu  %8lu\n", port, (unsigned long)r[port], (unsigned long)w[port]);
            }
        }
    }
    return total;
}

static void cmd_hold(uint32_t us) {
    hold_result_t res;
    if (!bm_hold(us ? us : 10, &res)) {
        printf("hold failed: %s\n", res.error);
        return;
    }
    printf("/HOLD low -> /HLDA low   %6lu ns  (the Z80 finished its machine cycle)\n", (unsigned long)res.grant_ns);
    printf("bus held                 %6lu ns\n", (unsigned long)res.held_ns);
    printf("/HOLD high -> /HLDA high %6lu ns\n", (unsigned long)res.release_ns);
    printf("pins while held: ");
    dpi_bus_print(res.pins_held);
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static void cmd_holdtest(uint32_t n, uint32_t us) {
    static uint32_t grant[HOLDTEST_MAX], release[HOLDTEST_MAX];
    if (n == 0 || n > HOLDTEST_MAX) {
        n = (n == 0) ? 1000 : HOLDTEST_MAX;
    }
    if (us == 0) {
        us = 10;
    }
    printf("I/O cycles per second before: %lu\n", (unsigned long)stats(false));

    uint32_t ok = 0, ior_high = 0, iow_high = 0;
    hold_result_t res;
    for (uint32_t i = 0; i < n; i++) {
        if (!bm_hold(us, &res)) {
            printf("hold #%lu failed: %s\n", (unsigned long)i, res.error);
            break;
        }
        grant[ok] = res.grant_ns;
        release[ok] = res.release_ns;
        ok++;
        // the Z80 lets /IOR and /IOW float while we have the bus, the pull-ups keep them high
        ior_high += (res.pins_held >> DPI_PIN_IOR) & 1u;
        iow_high += (res.pins_held >> DPI_PIN_IOW) & 1u;
        sleep_us(500);              // let the Z80 run between the holds
    }
    if (ok == 0) {
        return;
    }
    qsort(grant, ok, sizeof(uint32_t), cmp_u32);
    qsort(release, ok, sizeof(uint32_t), cmp_u32);
    printf("%lu holds of %lu us OK\n", (unsigned long)ok, (unsigned long)us);
    printf("/HOLD -> /HLDA low      ns: min %5lu  median %5lu  max %5lu\n",
           (unsigned long)grant[0], (unsigned long)grant[ok / 2], (unsigned long)grant[ok - 1]);
    printf("/HOLD off -> /HLDA high ns: min %5lu  median %5lu  max %5lu\n",
           (unsigned long)release[0], (unsigned long)release[ok / 2], (unsigned long)release[ok - 1]);
    printf("/IOR high during hold: %lu of %lu, /IOW high: %lu of %lu\n",
           (unsigned long)ior_high, (unsigned long)ok, (unsigned long)iow_high, (unsigned long)ok);
    printf("I/O cycles per second after: %lu\n", (unsigned long)stats(false));
}

static void cmd_rtl(void) {
    if (!pin_level(DPI_PIN_RES)) {
        printf("/RES is low: SAPI is off or already in reset, nothing to do\n");
        return;
    }
    gpio_set_dir(DPI_PIN_RTL, GPIO_OUT);    // /RTL is open-drain: output 0 = pulled low
    sleep_ms(100);
    gpio_set_dir(DPI_PIN_RTL, GPIO_IN);
    printf("SAPI reset\n");
}

static void execute(char *line) {
    char *cmd = strtok(line, " ");
    char *arg1 = strtok(NULL, " ");
    char *arg2 = strtok(NULL, " ");
    uint32_t n1 = arg1 ? (uint32_t)strtoul(arg1, NULL, 0) : 0;
    uint32_t n2 = arg2 ? (uint32_t)strtoul(arg2, NULL, 0) : 0;

    if (cmd == NULL) {
        return;
    } else if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "pins") == 0) {
        dpi_bus_print(dpi_bus_read());
    } else if (strcmp(cmd, "hold") == 0) {
        cmd_hold(n1);
    } else if (strcmp(cmd, "holdtest") == 0) {
        cmd_holdtest(n1, n2);
    } else if (strcmp(cmd, "stats") == 0) {
        stats(true);
    } else if (strcmp(cmd, "rtl") == 0) {
        cmd_rtl();
    } else {
        printf("unknown command '%s', try help\n", cmd);
    }
}

int main(void) {
    // Bus pins first: until now they are in the reset state (isolated, pull-down on).
    dpi_bus_init_passive();

    stdio_init_all();
    if (cyw43_arch_init() != 0) {
        printf("cyw43_arch_init failed, no LED\n");
    }
    sniffer_init();

    char line[LINE_MAX];
    size_t len = 0;
    int last_c = 0;
    bool was_connected = false;
    bool led = false;
    absolute_time_t next_blink = get_absolute_time();

    while (true) {
        // a terminal has just been opened -> greet it
        bool connected = stdio_usb_connected();
        if (connected && !was_connected) {
            print_help();
            printf("> ");
        }
        was_connected = connected;

        // heartbeat LED, without sleep_ms() so the console stays responsive
        if (time_reached(next_blink)) {
            led = !led;
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led);
            next_blink = delayed_by_ms(next_blink, 500);
        }

        // console: collect characters into 'line' until Enter
        int c = getchar_timeout_us(0);
        if (c == PICO_ERROR_TIMEOUT) {
            continue;
        }
        bool lf_after_cr = (c == '\n' && last_c == '\r');  // terminal sends CR LF: one Enter, not two
        last_c = c;
        if (lf_after_cr) {
            continue;
        }
        if (c == '\r' || c == '\n') {
            printf("\n");
            line[len] = '\0';
            execute(line);
            len = 0;
            printf("> ");
        } else if ((c == '\b' || c == 0x7F) && len > 0) {
            len--;
            printf("\b \b");                // erase the character in the terminal
        } else if (c >= ' ' && c < 0x7F && len < LINE_MAX - 1) {
            line[len++] = (char)c;
            putchar(c);                     // echo
        }
    }
}
