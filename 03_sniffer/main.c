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
    printf("  rtl         reset SAPI over /RTL\n");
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
