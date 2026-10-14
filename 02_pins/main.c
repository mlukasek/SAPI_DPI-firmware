// DPI firmware, step 2: bus pins as inputs, a small USB console, short circuit test,
// edge counting with GPIO interrupts and the first output: resetting SAPI over /RTL
//
// What to try here:
//  - configuring GPIO pads (pulls, Schmitt trigger, drive strength) and SIO inputs, see dpi_bus.c
//  - reading all pins at once with gpio_get_all()
//  - a non-blocking console: getchar_timeout_us(0) returns at once, so the main loop
//    can do other work (blink the LED, watch the pins) while waiting for a key
//  - GPIO interrupts: the hardware latches an edge, so short pulses are not missed
//  - open-drain output: /RTL is pulled low by switching the pin to output (its output value is 0)
//
// SAPI reset chain: /RTL (bus pin 1) is the RESET button line. JPR-1V debounces it, synchronises it
// with /M1 and turns it into a short /RES pulse (~6.2 us measured), which resets the cards.
//
// Commands (type into the terminal, finish with Enter):
//   help     list of commands
//   pins     print all bus signals once
//   watch    print the bus signals whenever they change, any key stops it
//   count    count /IOR, /IOW, /RES and /RTL edges per second using GPIO interrupts
//   rtl      reset SAPI: pull /RTL low for 100 ms and measure the /RES pulse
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
    printf("  count    count /IOR, /IOW, /RES, /RTL edges per second (interrupts), any key stops\n");
    printf("  rtl      reset SAPI: pull /RTL low for 100 ms, measure the /RES pulse\n");
    printf("  padtest  short circuit test (card OUTSIDE SAPI only!)\n");
    if (rp2350_chip_version() == 2) {
        printf("note: RP2350 A2, erratum E9: floating inputs may read 1 (~2.2 V)\n");
    }
}

static inline unsigned pin_level(uint pin) {
    return (dpi_bus_read() >> pin) & 1u;
}

// Poll the pins and print a line on every change until a key is pressed.
// Polling sees only changes slower than one loop pass (~ a few us); short bus pulses
// (/IOR, /IOW, a /RES pulse of 6 us) are missed. 'count' uses interrupts, step 3 the PIO.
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
// The latch is one bit per event type though: two falling edges before the handler runs count as one
// (a bouncing button). The SDK has one callback per CPU core for all GPIO interrupts; it gets the
// pin number and the events. Keep the callback short: it runs for every edge (thousands per second).

static volatile uint32_t ior_edges, iow_edges, res_falls, res_rises, rtl_falls, rtl_rises;
static volatile uint32_t res_fall_us, res_rise_us;     // time of the first /RES edges, for 'rtl'

static void bus_irq_callback(uint gpio, uint32_t events) {
    uint32_t now = time_us_32();
    switch (gpio) {
        case DPI_PIN_IOR: ior_edges++; break;
        case DPI_PIN_IOW: iow_edges++; break;
        case DPI_PIN_RES:
            if (events & GPIO_IRQ_EDGE_FALL) {
                if (res_falls++ == 0) res_fall_us = now;
            }
            if (events & GPIO_IRQ_EDGE_RISE) {
                if (res_rises++ == 0) res_rise_us = now;
            }
            break;
        case DPI_PIN_RTL:
            if (events & GPIO_IRQ_EDGE_FALL) rtl_falls++;
            if (events & GPIO_IRQ_EDGE_RISE) rtl_rises++;
            break;
        default: break;
    }
}

static void counters_start(bool with_strobes) {
    ior_edges = iow_edges = res_falls = res_rises = rtl_falls = rtl_rises = 0;
    const uint32_t both = GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE;
    gpio_set_irq_enabled_with_callback(DPI_PIN_RES, both, true, bus_irq_callback);
    gpio_set_irq_enabled(DPI_PIN_RTL, both, true);
    if (with_strobes) {
        gpio_set_irq_enabled(DPI_PIN_IOR, GPIO_IRQ_EDGE_FALL, true);
        gpio_set_irq_enabled(DPI_PIN_IOW, GPIO_IRQ_EDGE_FALL, true);
    }
}

static void counters_stop(void) {
    const uint32_t both = GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE;
    gpio_set_irq_enabled(DPI_PIN_IOR, GPIO_IRQ_EDGE_FALL, false);
    gpio_set_irq_enabled(DPI_PIN_IOW, GPIO_IRQ_EDGE_FALL, false);
    gpio_set_irq_enabled(DPI_PIN_RES, both, false);
    gpio_set_irq_enabled(DPI_PIN_RTL, both, false);
}

// Print once per second the /IOR and /IOW strobes and the /RES and /RTL edges.
// /RTL falls = RESET button presses (or anything else pulling /RTL, e.g. PicoROM).
static void cmd_count(void) {
    counters_start(true);
    printf("counting per second, press any key to stop\n");
    uint32_t last_ior = 0, last_iow = 0;
    absolute_time_t next = make_timeout_time_ms(1000);
    while (getchar_timeout_us(0) == PICO_ERROR_TIMEOUT) {
        if (!time_reached(next)) {
            continue;
        }
        next = delayed_by_ms(next, 1000);
        uint32_t ior = ior_edges, iow = iow_edges;     // copy, the interrupt keeps counting
        printf("/IOR %7lu/s  /IOW %7lu/s  /RES %u (falls %lu rises %lu)  /RTL %u (falls %lu rises %lu)\n",
               (unsigned long)(ior - last_ior), (unsigned long)(iow - last_iow),
               pin_level(DPI_PIN_RES), (unsigned long)res_falls, (unsigned long)res_rises,
               pin_level(DPI_PIN_RTL), (unsigned long)rtl_falls, (unsigned long)rtl_rises);
        last_ior = ior;
        last_iow = iow;
    }
    counters_stop();
    printf("stopped\n");
}

// Reset SAPI from the Pico, the same as pressing the RESET button.
//
// /RTL is open-drain: the pin output value is 0 since gpio_init(), so switching the direction to
// output pulls the line low (through R1 330 R), switching back to input releases it.
// navrh.md: hold /RTL low for >= 100 ms; the /RES pulse comes while /RTL is still held.
// RDY must not be held low at that time (JPR-1V samples the reset only during /M1) - we never drive RDY here.
static void cmd_rtl(void) {
    if (!pin_level(DPI_PIN_RES)) {
        printf("/RES is low: SAPI is off or already in reset, nothing to do\n");
        return;
    }
    counters_start(false);

    uint32_t t0 = time_us_32();
    gpio_set_dir(DPI_PIN_RTL, GPIO_OUT);    // pull /RTL low
    sleep_us(10);
    unsigned rtl_low = pin_level(DPI_PIN_RTL);
    sleep_ms(100);
    gpio_set_dir(DPI_PIN_RTL, GPIO_IN);     // release
    sleep_ms(10);
    counters_stop();

    printf("/RTL read back while pulled low: %u (expected 0)\n", rtl_low);
    if (res_falls == 0) {
        printf("no /RES pulse seen (CPU stuck in wait states? JPR-1V samples reset only during /M1)\n");
        return;
    }
    printf("/RES fell %lu us after /RTL went low\n", (unsigned long)(res_fall_us - t0));
    if (res_rises > 0 && res_rise_us >= res_fall_us) {
        // both edges are timestamped in the interrupt, so the width is accurate to ~1-2 us only
        printf("/RES pulse width about %lu us (falls %lu, rises %lu)\n",
               (unsigned long)(res_rise_us - res_fall_us),
               (unsigned long)res_falls, (unsigned long)res_rises);
    }
    printf("/RES now %u, /RTL now %u\n", pin_level(DPI_PIN_RES), pin_level(DPI_PIN_RTL));
}

static void cmd_padtest(void) {
    // /RES = 1 means SAPI is powered and the card is in it: never run the test there.
    // (Outside SAPI the floating /RES reads 0; this check cannot catch a powered-off SAPI.)
    if (pin_level(DPI_PIN_RES)) {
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
    } else if (strcmp(line, "rtl") == 0) {
        cmd_rtl();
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
