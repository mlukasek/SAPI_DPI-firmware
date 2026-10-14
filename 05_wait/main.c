// DPI firmware, step 5: RDY (WAIT) - the Z80 waits until the ARM has the answer
//
// What to try here:
//  - port_wait.pio: the PIO pulls RDY low ('set pindirs'), asks the ARM through the RX FIFO,
//    waits for the byte in the TX FIFO ('pull block'), drives the data and only then releases RDY
//  - port_wait.c: a PIO interrupt ("RX FIFO not empty") and a hardware alarm answer the Z80,
//    so the answer never depends on what the main loop is doing
//
// Commands (type into the terminal, finish with Enter):
//   help                 list of commands
//   pins                 print all bus signals once
//   wport <p> <v> [us]   answer reads of port p with value v (hex), keep the Z80 waiting us microseconds
//   wport off            stop answering
//   waittest [us]        check the WAIT path with the test ROM z80/porttest.asm
//   snoop [n]            capture the next n I/O cycles, then print them
//   snoopw [n]        the same, writes only
//   stats             reads and writes per port during one second
//   rtl               reset SAPI over /RTL

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "dpi_bus.h"
#include "sniffer.h"
#include "port_wait.h"

#define LINE_MAX     32
#define CAPTURE_MAX  4096

// test ROM z80/porttest.asm: reads PORTTEST_IN, writes the byte back to PORTTEST_ECHO
#define PORTTEST_IN    0xB0
#define PORTTEST_ECHO  0xB1

static io_cycle_t capture[CAPTURE_MAX];

static void print_help(void) {
    printf("\nDPI step 5: RDY (WAIT), the ARM answers\n");
    printf("  help                this text\n");
    printf("  pins                print all bus signals once\n");
    printf("  wport <p> <v> [us]  answer reads of port p with value v (hex), Z80 waits us microseconds\n");
    printf("  wport off           stop answering\n");
    printf("  waittest [us]       WAIT path with the test ROM z80/porttest.bin running in SAPI\n");
    printf("  snoop [n]     capture next n I/O cycles (default 64, max %d), any key stops early\n", CAPTURE_MAX);
    printf("  snoopw [n]    the same, writes only\n");
    printf("  stats         reads and writes per port during one second\n");
    printf("  rtl           reset SAPI over /RTL\n");
}

static inline unsigned pin_level(uint pin) {
    return (dpi_bus_read() >> pin) & 1u;
}

static bool key_pressed(void) {
    return getchar_timeout_us(0) != PICO_ERROR_TIMEOUT;
}

// Print the captured cycles, runs of identical cycles folded into one line with a count.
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
    printf("capturing %lu %s, any key stops early...\n", (unsigned long)n, reads ? "cycles" : "writes");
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

static void cmd_wport(const char *arg1, const char *arg2, const char *arg3) {
    if (arg1 && strcmp(arg1, "off") == 0) {
        port_wait_disable();
        printf("port off, RDY and D0-D7 released\n");
        return;
    }
    if (!arg1 || !arg2) {
        printf("usage: wport <p> <v> [us] (hex, hex, decimal) or wport off\n");
        return;
    }
    uint8_t p = (uint8_t)strtoul(arg1, NULL, 16);
    uint8_t v = (uint8_t)strtoul(arg2, NULL, 16);
    uint32_t us = arg3 ? (uint32_t)strtoul(arg3, NULL, 10) : 0;
    port_wait_enable(p, v, false, us);
    printf("answering IN %02Xh with %02Xh, the Z80 waits %lu us + interrupt latency%s\n", p, v, (unsigned long)us,
           pin_level(DPI_PIN_RES) ? "" : " (SAPI off or in reset: starts when /RES goes high)");
}

// waittest: like porttest in step 4, but every byte goes through the WAIT path:
// PIO pulls RDY low -> interrupt -> (alarm after 'us') -> ARM puts the byte -> PIO drives it, releases RDY.
// The test ROM writes every byte it read back to B1h, the echoes must count 00, 01, 02, ... without a gap.
static void cmd_waittest(uint32_t us) {
    const uint32_t want = 1024;
    printf("answering IN %02Xh with 00, 01, ... after %lu us of WAIT, checking echoes on OUT %02Xh...\n",
           PORTTEST_IN, (unsigned long)us, PORTTEST_ECHO);
    stdio_flush();
    sleep_ms(20);           // let USB send the line: no printing from now on until the capture is done

    sniffer_flush();
    port_wait_enable(PORTTEST_IN, 0x00, true, us);
    uint32_t count = 0;
    absolute_time_t timeout = make_timeout_time_ms(3000 + want * us / 1000);
    while (count < want && !time_reached(timeout)) {
        io_cycle_t c;
        if (sniffer_poll(&c, false, true) && c.addr == PORTTEST_ECHO) {
            capture[count++] = c;
        }
    }
    uint32_t answered = port_wait_answered();
    port_wait_disable();
    printf("%lu reads answered by the ARM\n", (unsigned long)answered);

    if (count < want) {
        printf("only %lu echoes - is porttest.bin running?\n", (unsigned long)count);
        print_capture(count < 16 ? count : 16);
        return;
    }

    // the first echo may still be a read from before the port was on; start at the first 00, 01
    uint32_t s = 0;
    while (s < 16 && !(capture[s].data == 0x00 && capture[s + 1].data == 0x01)) {
        s++;
    }
    uint32_t errors = 0;
    uint8_t wrong = 0, seen0 = 0, seen1 = 0;
    for (uint32_t k = s; k < count; k++) {
        uint8_t expected = (uint8_t)(k - s);
        uint8_t got = capture[k].data;
        wrong |= got ^ expected;
        seen0 |= (uint8_t)~got;
        seen1 |= got;
        if (got != expected) {
            if (errors < 10) {
                printf("  echo #%lu: expected %02X, got %02X\n", (unsigned long)(k - s), expected, got);
            }
            errors++;
        }
    }
    printf("%lu echoes checked (from #%lu), %lu error(s)\n",
           (unsigned long)(count - s), (unsigned long)s, (unsigned long)errors);
    int bad = 0;
    for (int bit = 0; bit < 8; bit++) {
        uint8_t m = (uint8_t)(1u << bit);
        bool ok = !(wrong & m) && (seen0 & m) && (seen1 & m);
        printf("  D%d out  %s\n", bit, ok ? "PASS" : "FAIL");
        bad += ok ? 0 : 1;
    }
    printf("waittest %s: Z80 held with RDY, data from the ARM\n", bad == 0 && errors == 0 ? "PASSED" : "FAILED");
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
    char *arg3 = strtok(NULL, " ");
    uint32_t n = arg1 ? (uint32_t)strtoul(arg1, NULL, 0) : 0;

    if (cmd == NULL) {
        return;
    } else if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "pins") == 0) {
        dpi_bus_print(dpi_bus_read());
    } else if (strcmp(cmd, "wport") == 0) {
        cmd_wport(arg1, arg2, arg3);
    } else if (strcmp(cmd, "waittest") == 0) {
        cmd_waittest(n);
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
    port_wait_init();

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
