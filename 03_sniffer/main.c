// DPI firmware, step 3: the first PIO program - a passive sniffer of SAPI I/O cycles
//
// What to try here:
//  - io_cycle.pio: a PIO program, pioasm turns it into io_cycle.pio.h at build time
//  - two state machines running the same program (one for /IOR, one for /IOW)
//  - the RX FIFO between a state machine and the ARM core
//  - capturing fast into RAM first and printing afterwards: USB printing is far slower than the bus
//
// Commands (type into the terminal, finish with Enter):
//   help           list of commands
//   pins           print all bus signals once
//   snoop [n]      capture the next n I/O cycles (reads and writes), then print them
//   snoopw [n]     the same, writes only (reads of polled status ports would fill the buffer)
//   stats          count reads and writes per port for one second
//   iotest         check A0-A7 and D0-D7 against the test ROM z80/iotest.asm
//   rtl            reset SAPI over /RTL (for example right after 'snoopw')

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "dpi_bus.h"
#include "sniffer.h"

#define LINE_MAX     32
#define CAPTURE_MAX  4096

static io_cycle_t capture[CAPTURE_MAX];

static void print_help(void) {
    printf("\nDPI step 3: I/O cycle sniffer (PIO)\n");
    printf("  help        this text\n");
    printf("  pins        print all bus signals once\n");
    printf("  snoop [n]   capture next n I/O cycles (default 64, max %d), any key stops early\n", CAPTURE_MAX);
    printf("  snoopw [n]  the same, writes only\n");
    printf("  stats       reads and writes per port during one second\n");
    printf("  iotest      check A0-A7, D0-D7 with the test ROM z80/iotest.bin running in SAPI\n");
    printf("  rtl        reset SAPI over /RTL\n");
}

static inline unsigned pin_level(uint pin) {
    return (dpi_bus_read() >> pin) & 1u;
}

static bool key_pressed(void) {
    return getchar_timeout_us(0) != PICO_ERROR_TIMEOUT;
}

// Print the captured cycles. Runs of identical cycles (same kind, port and data) are folded
// into one line with a repeat count, e.g. a polling loop reading a status port.
static void print_capture(uint32_t count) {
    uint32_t i = 0;
    while (i < count) {
        uint32_t run = 1;
        while (i + run < count &&
               capture[i + run].kind == capture[i].kind &&
               capture[i + run].addr == capture[i].addr &&
               capture[i + run].data == capture[i].data) {
            run++;
        }
        uint32_t dt = capture[i].t_us - capture[0].t_us;
        printf("%9lu us  %c %02X %02X", (unsigned long)dt, capture[i].kind, capture[i].addr, capture[i].data);
        if (run > 1) {
            printf("   x%lu", (unsigned long)run);
        }
        printf("\n");
        i += run;
    }
}

static void cmd_snoop(uint32_t n, bool reads) {
    if (n == 0 || n > CAPTURE_MAX) {
        n = (n == 0) ? 64 : CAPTURE_MAX;
    }
    if (!pin_level(DPI_PIN_RES)) {
        printf("note: /RES is low, SAPI is off or in reset\n");
    }
    printf("capturing %lu %s, any key stops early...\n", (unsigned long)n, reads ? "cycles" : "writes");

    // Tight loop: take cycles from the FIFOs as fast as possible, print only at the end.
    sniffer_flush();
    uint32_t count = 0;
    while (count < n) {
        if (sniffer_poll(&capture[count], reads, true)) {
            count++;
        } else if (key_pressed()) {
            break;
        }
    }
    printf("captured %lu\n", (unsigned long)count);
    print_capture(count);
}

static void cmd_stats(void) {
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

// --- iotest: check every address and data input against the test ROM z80/iotest.asm ---
//
// The ROM writes each of the 20 data patterns to each of the 16 test ports (320 writes),
// pauses and repeats. Both tables must stay identical to the ones in iotest.asm.

static const uint8_t test_ports[] = {
    0x80, 0x81, 0x82, 0x84, 0x88, 0x90, 0xA0, 0xC0,
    0xFE, 0xFD, 0xFB, 0xF7, 0xEF, 0xDF, 0xBF, 0x7F,
};
static const uint8_t test_data[] = {
    0x00, 0xFF, 0x55, 0xAA,
    0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80,
    0xFE, 0xFD, 0xFB, 0xF7, 0xEF, 0xDF, 0xBF, 0x7F,
};
#define N_PORTS   (sizeof(test_ports) / sizeof(test_ports[0]))
#define N_DATA    (sizeof(test_data) / sizeof(test_data[0]))
#define N_ROUND   (N_PORTS * N_DATA)

// Print one line per signal: did it ever read wrong, was it seen both as 0 and as 1.
static int report_bits(const char *name, uint8_t wrong, uint8_t seen0, uint8_t seen1) {
    int bad = 0;
    for (int bit = 0; bit < 8; bit++) {
        uint8_t m = (uint8_t)(1u << bit);
        bool ok = !(wrong & m) && (seen0 & m) && (seen1 & m);
        printf("  %s%d  %s%s%s\n", name, bit, ok ? "PASS" : "FAIL",
               (wrong & m) ? "  (read wrong)" : "",
               (!(seen0 & m) || !(seen1 & m)) ? "  (not seen in both levels)" : "");
        bad += ok ? 0 : 1;
    }
    return bad;
}

static void cmd_iotest(void) {
    printf("waiting for the test ROM writes (2 rounds of %u), any key stops...\n", (unsigned)N_ROUND);

    // capture two full rounds, so that one complete round is surely inside
    uint32_t want = 2 * N_ROUND, count = 0;
    sniffer_flush();
    while (count < want) {
        if (sniffer_poll(&capture[count], false, true)) {
            count++;
        } else if (key_pressed()) {
            printf("stopped, %lu writes captured\n", (unsigned long)count);
            return;
        }
    }

    // find the start of a round: port 80h, data 00h, followed by port 80h, data FFh
    uint32_t s = 0;
    while (s + N_ROUND <= count &&
           !(capture[s].addr == 0x80 && capture[s].data == 0x00 &&
             capture[s + 1].addr == 0x80 && capture[s + 1].data == 0xFF)) {
        s++;
    }
    if (s + N_ROUND > count) {
        printf("no complete round found - is iotest.bin running? first writes:\n");
        print_capture(count < 16 ? count : 16);
        return;
    }

    uint8_t a_wrong = 0, a_seen0 = 0, a_seen1 = 0;
    uint8_t d_wrong = 0, d_seen0 = 0, d_seen1 = 0;
    uint32_t mismatches = 0;
    for (uint32_t k = 0; k < N_ROUND; k++) {
        const io_cycle_t *c = &capture[s + k];
        uint8_t ea = test_ports[k / N_DATA];
        uint8_t ed = test_data[k % N_DATA];
        a_wrong |= c->addr ^ ea;
        d_wrong |= c->data ^ ed;
        a_seen0 |= (uint8_t)~c->addr;   a_seen1 |= c->addr;
        d_seen0 |= (uint8_t)~c->data;   d_seen1 |= c->data;
        if (c->addr != ea || c->data != ed) {
            if (mismatches < 10) {
                printf("  #%lu: expected W %02X %02X, got W %02X %02X\n",
                       (unsigned long)k, ea, ed, c->addr, c->data);
            }
            mismatches++;
        }
    }

    printf("one round of %u writes checked, %lu mismatch(es)\n", (unsigned)N_ROUND, (unsigned long)mismatches);
    int bad = report_bits("A", a_wrong, a_seen0, a_seen1);
    bad += report_bits("D", d_wrong, d_seen0, d_seen1);
    printf("iotest %s: A0-A7, D0-D7 and /IOW\n", bad == 0 && mismatches == 0 ? "PASSED" : "FAILED");
}

// Reset SAPI the same way as in step 2: /RTL is open-drain, its output value is 0,
// so switching the pin to output pulls the line low. Held 100 ms (navrh.md).
static void cmd_rtl(void) {
    if (!pin_level(DPI_PIN_RES)) {
        printf("/RES is low: SAPI is off or already in reset, nothing to do\n");
        return;
    }
    gpio_set_dir(DPI_PIN_RTL, GPIO_OUT);
    sleep_ms(100);
    gpio_set_dir(DPI_PIN_RTL, GPIO_IN);
    printf("SAPI reset\n");
}

static void execute(char *line) {
    char *cmd = strtok(line, " ");
    char *arg = strtok(NULL, " ");
    uint32_t n = arg ? (uint32_t)strtoul(arg, NULL, 0) : 0;

    if (cmd == NULL) {
        return;
    } else if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "pins") == 0) {
        dpi_bus_print(dpi_bus_read());
    } else if (strcmp(cmd, "snoop") == 0) {
        cmd_snoop(n, true);
    } else if (strcmp(cmd, "snoopw") == 0) {
        cmd_snoop(n, false);
    } else if (strcmp(cmd, "stats") == 0) {
        cmd_stats();
    } else if (strcmp(cmd, "iotest") == 0) {
        cmd_iotest();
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
    // after cyw43_arch_init(): the Wi-Fi driver claims its PIO state machine first, we take free ones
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
