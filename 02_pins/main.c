// DPI firmware, step 2: bus pins as inputs, a small USB console, short circuit test
//
// What to try here:
//  - configuring GPIO pads (pulls, Schmitt trigger, drive strength) and SIO inputs, see dpi_bus.c
//  - reading all pins at once with gpio_get_all()
//  - a non-blocking console: getchar_timeout_us(0) returns at once, so the main loop
//    can do other work (blink the LED, watch the pins) while waiting for a key
//
// Commands (type into the terminal, finish with Enter):
//   help     list of commands
//   pins     print all bus signals once
//   watch    print the bus signals whenever they change, any key stops it
//   count    count /IOR, /IOW and /RES edges per second using GPIO interrupts
//   padtest  short circuit test, ONLY with the card outside SAPI

#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "dpi_bus.h"

#define LINE_MAX 32

static void print_help(void) {
    printf("\nDPI step 2: bus pins\n");
    printf("  help     this text\n");
    printf("  pins     print all bus signals once\n");
    printf("  watch    print bus signals on every change, any key stops\n");
    printf("  count    count /IOR, /IOW and /RES edges per second (interrupts), any key stops\n");
    printf("  padtest  short circuit test (card OUTSIDE SAPI only!)\n");
    if (rp2350_chip_version() == 2) {
        printf("note: RP2350 A2, erratum E9: floating inputs may read 1 (~2.2 V)\n");
    }
}

// Poll the pins and print a line on every change until a key is pressed.
// Polling sees only changes slower than one loop pass (~ a few us); short bus pulses
// (/IOR, /IOW, a /RES pulse of 6 us) are missed. Step 4 uses interrupts, step 5 the PIO.
static void cmd_watch(void) {
    printf("watching, press any key to stop\n");
    uint32_t last = dpi_bus_read();
    dpi_bus_print(last);
    while (getchar_timeout_us(0) == PICO_ERROR_TIMEOUT) {
        uint32_t now = dpi_bus_read();
        if (now != last) {
            printf("%10lu us  ", (unsigned long)time_us_32());
            dpi_bus_print(now);
            last = now;
        }
    }
    printf("stopped\n");
}

// --- edge counters in a GPIO interrupt ---
//
// Every bank 0 GPIO can raise an interrupt on a level or an edge. The hardware latches the edge,
// so even a 6 us /RES pulse or a 0.6 us /IOW strobe is never missed, unlike in 'watch'.
// The SDK has one callback per CPU core for all GPIO interrupts; it gets the pin number and the events.
// Keep the callback short: it runs for every single edge (thousands per second on /IOR).

static volatile uint32_t ior_edges, iow_edges, res_falls, res_rises;

static void bus_irq_callback(uint gpio, uint32_t events) {
    switch (gpio) {
        case DPI_PIN_IOR: ior_edges++; break;
        case DPI_PIN_IOW: iow_edges++; break;
        case DPI_PIN_RES:
            if (events & GPIO_IRQ_EDGE_FALL) res_falls++;
            if (events & GPIO_IRQ_EDGE_RISE) res_rises++;
            break;
        default: break;
    }
}

// Print once per second how many /IOR and /IOW strobes came and how many times /RES changed.
static void cmd_count(void) {
    ior_edges = iow_edges = res_falls = res_rises = 0;
    gpio_set_irq_enabled_with_callback(DPI_PIN_IOR, GPIO_IRQ_EDGE_FALL, true, bus_irq_callback);
    gpio_set_irq_enabled(DPI_PIN_IOW, GPIO_IRQ_EDGE_FALL, true);
    gpio_set_irq_enabled(DPI_PIN_RES, GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE, true);

    printf("counting per second, press any key to stop\n");
    uint32_t last_ior = 0, last_iow = 0;
    absolute_time_t next = make_timeout_time_ms(1000);
    while (getchar_timeout_us(0) == PICO_ERROR_TIMEOUT) {
        if (!time_reached(next)) {
            continue;
        }
        next = delayed_by_ms(next, 1000);
        uint32_t ior = ior_edges, iow = iow_edges;     // copy, the interrupt keeps counting
        printf("/IOR %7lu/s  /IOW %7lu/s  /RES now %u, falls %lu rises %lu\n",
               (unsigned long)(ior - last_ior), (unsigned long)(iow - last_iow),
               (dpi_bus_read() >> DPI_PIN_RES) & 1u,
               (unsigned long)res_falls, (unsigned long)res_rises);
        last_ior = ior;
        last_iow = iow;
    }

    gpio_set_irq_enabled(DPI_PIN_IOR, GPIO_IRQ_EDGE_FALL, false);
    gpio_set_irq_enabled(DPI_PIN_IOW, GPIO_IRQ_EDGE_FALL, false);
    gpio_set_irq_enabled(DPI_PIN_RES, GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE, false);
    printf("stopped\n");
}

static void cmd_padtest(void) {
    // /RES = 1 means SAPI is powered and the card is in it: never run the test there.
    // (Outside SAPI the floating /RES reads 0; this check cannot catch a powered-off SAPI.)
    if ((dpi_bus_read() >> DPI_PIN_RES) & 1u) {
        printf("/RES is high: the card is in a running SAPI, padtest refused\n");
        return;
    }
    printf("Short circuit test drives pins LOW and uses pull-ups.\n");
    printf("The card must be OUTSIDE SAPI. Continue? [y/n] ");
    int c;
    while ((c = getchar_timeout_us(0)) == PICO_ERROR_TIMEOUT) {
        tight_loop_contents();
    }
    printf("%c\n", c);
    if (c != 'y' && c != 'Y') {
        printf("cancelled\n");
        return;
    }
    int problems = dpi_bus_padtest();
    if (problems == 0) {
        printf("padtest OK: no shorts on GP0..GP22\n");
    } else {
        printf("padtest FAILED: %d problem(s)\n", problems);
    }
}

static void execute(const char *line) {
    if (strcmp(line, "") == 0) {
        return;
    } else if (strcmp(line, "help") == 0) {
        print_help();
    } else if (strcmp(line, "pins") == 0) {
        dpi_bus_print(dpi_bus_read());
    } else if (strcmp(line, "watch") == 0) {
        cmd_watch();
    } else if (strcmp(line, "count") == 0) {
        cmd_count();
    } else if (strcmp(line, "padtest") == 0) {
        cmd_padtest();
    } else {
        printf("unknown command '%s', try help\n", line);
    }
}

int main(void) {
    // Bus pins first: until now they are in the reset state (isolated, pull-down on).
    dpi_bus_init_passive();

    stdio_init_all();
    if (cyw43_arch_init() != 0) {
        printf("cyw43_arch_init failed, no LED\n");
    }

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
