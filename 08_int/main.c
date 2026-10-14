// DPI firmware, step 8: interrupts to the Z80 - /INT0 and /INTA (JP1/JP2 on DPI-1L in INT)
//
// What to try here:
//  - int_line.c: a level-triggered interrupt line, released at the acknowledge (/INTA)
//  - the test ROM z80/inttest.asm (IM 1) counts the interrupts and reports the count on port B1h;
//    the sniffer from step 3 reads it, so every interrupt is checked end to end
//
// Commands (type into the terminal, finish with Enter):
//   help           list of commands
//   pins           print all bus signals once
//   int            raise one interrupt, print the time /INT0 -> /INTA
//   inttest [n]    n interrupts (default 1000), check the handler ran exactly once for each
//   stats          reads and writes per port during one second
//   rtl            reset SAPI over /RTL

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "dpi_bus.h"
#include "sniffer.h"
#include "int_line.h"

#define LINE_MAX 32
#define INTTEST_MAX 4096
#define REPORT_PORT 0xB1      // z80/inttest.asm writes its interrupt count here

static void print_help(void) {
    printf("\nDPI step 8: interrupts, /INT0 and /INTA (JP1/JP2 in INT)\n");
    printf("  help          this text\n");
    printf("  pins          print all bus signals once\n");
    printf("  int           raise one interrupt, time /INT0 -> /INTA\n");
    printf("  inttest [n]   n interrupts (default 1000) with z80/inttest.bin running in SAPI\n");
    printf("  stats         reads and writes per port during one second\n");
    printf("  rtl           reset SAPI over /RTL\n");
}

static inline unsigned pin_level(uint pin) {
    return (dpi_bus_read() >> pin) & 1u;
}

static void stats(void) {
    static uint32_t r[256], w[256];
    memset(r, 0, sizeof(r));
    memset(w, 0, sizeof(w));
    sniffer_flush();
    io_cycle_t c;
    absolute_time_t end = make_timeout_time_ms(1000);
    while (!time_reached(end)) {
        if (sniffer_poll(&c, true, true)) {
            if (c.kind == 'R') r[c.addr]++; else w[c.addr]++;
        }
    }
    printf("port   reads/s  writes/s\n");
    for (int port = 0; port < 256; port++) {
        if (r[port] || w[port]) {
            printf("  %02X  %8lu  %8lu\n", port, (unsigned long)r[port], (unsigned long)w[port]);
        }
    }
}

// wait up to 'us' for the next write to REPORT_PORT; returns -1 if none came
static int wait_report(uint32_t us) {
    absolute_time_t end = make_timeout_time_us(us);
    io_cycle_t c;
    while (!time_reached(end)) {
        if (sniffer_poll(&c, false, true) && c.addr == REPORT_PORT) {
            return c.data;
        }
    }
    return -1;
}

static void cmd_int(void) {
    uint32_t ns;
    sniffer_flush();
    const char *err = int_raise(&ns);
    if (err) {
        printf("int failed: %s\n", err);
        return;
    }
    int report = wait_report(2000);
    printf("/INT0 low -> /INTA low  %lu ns", (unsigned long)ns);
    if (report >= 0) {
        printf(", handler reported count %02X\n", report);
    } else {
        printf(", no report on port %02Xh (inttest.bin not running?)\n", REPORT_PORT);
    }
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static void cmd_inttest(uint32_t n) {
    static uint32_t lat[INTTEST_MAX];
    if (n == 0 || n > INTTEST_MAX) {
        n = (n == 0) ? 1000 : INTTEST_MAX;
    }
    sniffer_flush();
    int last = -1;
    uint32_t ok = 0, missing = 0, wrong = 0;
    for (uint32_t i = 0; i < n; i++) {
        const char *err = int_raise(&lat[ok]);
        if (err) {
            printf("interrupt #%lu: %s\n", (unsigned long)i, err);
            break;
        }
        ok++;
        int report = wait_report(2000);              // the handler takes a few us
        if (report < 0) {
            missing++;
        } else {
            if (last >= 0 && report != ((last + 1) & 0xFF)) {
                if (wrong < 5) {
                    printf("  interrupt #%lu: count %02X after %02X\n", (unsigned long)i, report, last);
                }
                wrong++;
            }
            last = report;
        }
        sleep_us(200);
    }
    // a second run of the handler for one request (line released too late) would show up here
    uint32_t extra = 0;
    while (wait_report(5000) >= 0) {
        extra++;
    }
    if (ok == 0) {
        return;
    }
    qsort(lat, ok, sizeof(uint32_t), cmp_u32);
    printf("%lu interrupts: %lu without report, %lu out of sequence, %lu extra handler runs\n",
           (unsigned long)ok, (unsigned long)missing, (unsigned long)wrong, (unsigned long)extra);
    printf("/INT0 -> /INTA ns: min %lu  median %lu  max %lu\n",
           (unsigned long)lat[0], (unsigned long)lat[ok / 2], (unsigned long)lat[ok - 1]);
    printf("inttest %s\n", (missing == 0 && wrong == 0 && extra == 0 && ok == n) ? "PASSED" : "FAILED");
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
    uint32_t n1 = arg1 ? (uint32_t)strtoul(arg1, NULL, 0) : 0;

    if (cmd == NULL) {
        return;
    } else if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "pins") == 0) {
        dpi_bus_print(dpi_bus_read());
    } else if (strcmp(cmd, "int") == 0) {
        cmd_int();
    } else if (strcmp(cmd, "inttest") == 0) {
        cmd_inttest(n1);
    } else if (strcmp(cmd, "stats") == 0) {
        stats();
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
